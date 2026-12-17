#include "nand_log.h"
#include <string.h>

typedef unsigned char Uint8;

#define SEG_TV_MAGIC               0x5456U
#define SEG_TV_MAGIC_INDEX         0U
#define SEG_TV_BATTERY_INDEX       1U
#define SEG_TV_TEMPERATURE_INDEX   2U
#define SEG_TV_FLAGS_INDEX         3U
#define SEG_TV_SAMPLED_MS_INDEX    4U
#define SEG_TV_CRC_INDEX           6U

extern struct parameter_page_t device_info;
extern volatile int FlagWrRdOK;
extern volatile Uint16 NandWritePages;
extern volatile Uint16 NandWriteStatus;
extern volatile Uint32 g_next_seg_idx;
extern volatile Uint32 g_dump_seg_idx;
extern volatile Uint32 g_wave_count;
extern volatile Uint32 g_next_wave_id;
extern volatile Uint16 g_pair_pending;
extern volatile Uint32 g_pair_seg_a_idx;
extern volatile Uint32 g_pair_seg_a_wave_id;
extern volatile Uint16 g_pair_seg_a_data_crc;
extern Uint16 NAND_PageBuf[NAND_PAGE_BUFFER_WORDS];
extern volatile Uint16 g_pair_tail_a[SEG_TAIL_WORDS + SEG_COMMIT_RECORD_WORDS];
#if NAND_STRICT_VERIFY_ENABLE
extern Uint16 NAND_VerifyPageBuf[NAND_PAGE_BUFFER_WORDS];
#endif

extern void CaptureFailure(Uint16 code, Uint32 seg_idx, Uint16 page, Uint16 word,
                           Uint16 expected, Uint16 actual, Uint32 info);
extern MT_uint8 NAND_Read_BadBlockMarker_RawDiag(nand_addr_t addr, MT_uint32 *marker);

static void Log_ClearResultInit(log_clear_result_t *result);
static void Log_HealthStatsInit(log_health_stats_t *stats);
static Uint16 Log_ReadClearBadMarkers(nand_addr_t addr,
                                      MT_uint32 *marker_p0,
                                      MT_uint32 *marker_p1,
                                      MT_uint8 *ret_p0,
                                      MT_uint8 *ret_p1,
                                      Uint16 *fail_page);
static void Log_ResetMapCache(void);
static Uint16 Log_RuntimeBadContains(Uint32 physical_block);
static Uint16 Log_RegisterRuntimeBad(Uint32 physical_block);
static Uint16 Log_ProgramAndVerifyBadMarker(nand_addr_t addr);
static Uint16 Log_PersistBadMarker(nand_addr_t addr);
static void Log_SaveRecoveryInit(log_save_recovery_t *result);
static void BuildSegmentTVRecord(Uint16 *record, Uint32 seg_idx, Uint32 wave_id,
                                 const segment_tv_t *tv);

/* 与A段尾数据一起暂存，只在配对状态和A段序号均匹配时使用。 */
static Uint16 g_pair_tv_a[SEG_TV_RECORD_WORDS];
static Uint16 g_pair_dual_a[DUAL_WORDS];
/* Bind the new record to the existing local commit. Neither old commit nor
 * TV offsets change. A missing/bad record cannot become a matched segment. */
static Uint16 DualCRC(const Uint16 *r, Uint32 seg, Uint32 wave, Uint16 data)
{
  Uint16 id[5];
  Commit_SetU32(id,0,seg);
  Commit_SetU32(id,2,wave);
  id[4]=data;
  return CRC16_WordsUpdate(CRC16_Words(id,5),r,DUAL_WORDS-1UL);
}
static void WriteDual(Uint16 *r, const dual_meta_t *d, Uint16 data)
{
  r[0]=0xD701U; r[1]=d->role;
  Commit_SetU32(r,2,d->run); Commit_SetU32(r,4,d->seq);
  Commit_SetU32(r,6,d->peer); Commit_SetU32(r,8,d->first);
  Commit_SetU32(r,10,d->span);
  r[12]=DualCRC(r,g_next_seg_idx,g_next_wave_id,data);
}
static void ReadDual(const Uint16 *r, segment_meta_t *m)
{
  m->dual.role=0U;
  if(r[0]!=0xD701U || (r[1]!=2U && r[1]!=3U) ||
     r[12]!=DualCRC(r,m->seg_idx,m->wave_id,m->data_crc) ||
     !Commit_GetU32(r,2) || Commit_GetU32(r,4)>m->seg_idx ||
     Commit_GetU32(r,4)>Commit_GetU32(r,6) ||
     ((Commit_GetU32(r,6)^m->seg_idx)&1UL) ||
     ((Commit_GetU32(r,4)^m->seg_idx)&1UL)) return;
  m->dual.role=r[1]; m->dual.run=Commit_GetU32(r,2);
  m->dual.seq=Commit_GetU32(r,4); m->dual.peer=Commit_GetU32(r,6);
  m->dual.first=Commit_GetU32(r,8); m->dual.span=Commit_GetU32(r,10);
}
static Uint16 g_runtime_bad_bitmap[LOG_RUNTIME_BAD_BITMAP_WORDS];
static log_save_recovery_t g_last_save_recovery;
static Uint32 g_map_cache_logical_block = 0xFFFFFFFFUL;
static Uint32 g_map_cache_physical_block = 0xFFFFFFFFUL;
static Uint32 g_map_cache_skip_count = 0xFFFFFFFFUL;
static Uint32 g_scan_hole_pair_count = 0UL;
static Uint32 g_scan_last_hole_seg = 0xFFFFFFFFUL;

static void Log_ClearResultInit(log_clear_result_t *result)
{
  if(result == (log_clear_result_t *)0)
  {
    return;
  }

  result->fail_reason = LOG_CLEAR_FAIL_NONE;
  result->block = 0UL;
  result->page = 0U;
  result->expected = 0U;
  result->actual = 0U;
  result->info = 0UL;
  result->known_bad_count = 0UL;
  result->new_bad_count = 0UL;
  result->retry_recovered_count = 0UL;
  result->marker_persist_fail_count = 0UL;
  result->last_bad_block = 0xFFFFFFFFUL;
}

static void Log_HealthStatsInit(log_health_stats_t *stats)
{
  if(stats == (log_health_stats_t *)0)
  {
    return;
  }

  stats->total_blocks = 0UL;
  stats->good_blocks = 0UL;
  stats->bad_blocks = 0UL;
  stats->oob_bad_blocks = 0UL;
  stats->runtime_bad_blocks = 0UL;
  stats->unknown_blocks = 0UL;
  stats->marker_read_fail_count = 0UL;
  stats->health_basis_points = 0UL;
  stats->last_marker_read_fail_block = 0xFFFFFFFFUL;
}

static void Log_SaveRecoveryInit(log_save_recovery_t *result)
{
  if(result == (log_save_recovery_t *)0)
  {
    return;
  }

  result->new_bad_count = 0UL;
  result->retry_recovered_count = 0UL;
  result->marker_persist_fail_count = 0UL;
  result->last_bad_block = 0xFFFFFFFFUL;
}

void Log_GetLastSaveRecovery(log_save_recovery_t *result)
{
  if(result == (log_save_recovery_t *)0)
  {
    return;
  }

  *result = g_last_save_recovery;
}

static void Log_ResetMapCache(void)
{
  g_map_cache_logical_block = 0xFFFFFFFFUL;
  g_map_cache_physical_block = 0xFFFFFFFFUL;
  g_map_cache_skip_count = 0xFFFFFFFFUL;
}

void Log_RuntimeBadInit(void)
{
  Uint32 i;

  Log_SaveRecoveryInit(&g_last_save_recovery);

  for(i = 0UL; i < LOG_RUNTIME_BAD_BITMAP_WORDS; i++)
  {
    g_runtime_bad_bitmap[i] = 0U;
  }

  Log_ResetMapCache();
}

static Uint16 Log_RuntimeBadContains(Uint32 physical_block)
{
  Uint32 word_index;
  Uint16 bit_mask;

  if(physical_block >= LOG_MAX_TRACKED_BLOCKS)
  {
    return 0U;
  }

  word_index = physical_block / LOG_RUNTIME_BAD_WORD_BITS;
  bit_mask = (Uint16)(1UL << (physical_block % LOG_RUNTIME_BAD_WORD_BITS));
  return ((g_runtime_bad_bitmap[word_index] & bit_mask) != 0U) ? 1U : 0U;
}

static Uint16 Log_RegisterRuntimeBad(Uint32 physical_block)
{
  Uint32 word_index;
  Uint16 bit_mask;

  if((physical_block < LOG_START_BLOCK) ||
     (physical_block >= device_info.blocks_per_lun) ||
     (physical_block >= LOG_MAX_TRACKED_BLOCKS))
  {
    return 0U;
  }

  word_index = physical_block / LOG_RUNTIME_BAD_WORD_BITS;
  bit_mask = (Uint16)(1UL << (physical_block % LOG_RUNTIME_BAD_WORD_BITS));
  g_runtime_bad_bitmap[word_index] |= bit_mask;
  Log_ResetMapCache();
  return 1U;
}

static Uint16 Log_ProgramAndVerifyBadMarker(nand_addr_t addr)
{
  flash_width marker_word;
  MT_uint32 marker;

  marker_word = (flash_width)0x0000U;
  (void)NAND_Spare_Program(addr, &marker_word, 1UL);

  marker = 0xFFFFFFFFUL;
  (void)NAND_Read_BadBlockMarker_RawDiag(addr, &marker);
  if((marker != 0xFFFFFFFFUL) &&
     ((marker & 0x000000FFUL) != 0x000000FFUL))
  {
    return 1U;
  }

  return 0U;
}

static Uint16 Log_PersistBadMarker(nand_addr_t addr)
{
  Uint16 page0_marked;
  Uint16 page1_marked;

  addr.column = 0UL;
  addr.page = 0UL;
  page0_marked = Log_ProgramAndVerifyBadMarker(addr);

  addr.page = 1UL;
  page1_marked = Log_ProgramAndVerifyBadMarker(addr);

  return ((page0_marked != 0U) || (page1_marked != 0U)) ? 1U : 0U;
}

static Uint16 Log_ReadClearBadMarkers(nand_addr_t addr,
                                      MT_uint32 *marker_p0,
                                      MT_uint32 *marker_p1,
                                      MT_uint8 *ret_p0,
                                      MT_uint8 *ret_p1,
                                      Uint16 *fail_page)
{
  MT_uint32 marker0;
  MT_uint32 marker1;

  marker0 = 0xFFFFFFFFUL;
  marker1 = 0xFFFFFFFFUL;

  addr.page = 0UL;
  *ret_p0 = NAND_Read_BadBlockMarker_RawDiag(addr, &marker0);
  *marker_p0 = marker0;
  if(marker0 == 0xFFFFFFFFUL)
  {
    *fail_page = 0U;
    return 0U;
  }

  addr.page = 1UL;
  *ret_p1 = NAND_Read_BadBlockMarker_RawDiag(addr, &marker1);
  *marker_p1 = marker1;
  if(marker1 == 0xFFFFFFFFUL)
  {
    *fail_page = 1U;
    return 0U;
  }

  *fail_page = 0xFFFFU;
  return 1U;
}

static Uint16 CRC16_UpdateByte(Uint16 crc, Uint8 data)
{
  Uint16 bit_idx;

  crc ^= ((Uint16)data << 8);
  for(bit_idx = 0U; bit_idx < 8U; bit_idx++)
  {
    if((crc & 0x8000U) != 0U)
    {
      crc = (Uint16)((crc << 1) ^ 0x1021U);
    }
    else
    {
      crc <<= 1;
    }
  }
  return crc;
}

Uint16 CRC16_WordsUpdate(Uint16 crc, const Uint16 *pdata, Uint32 word_count)
{
  Uint32 i;

  for(i = 0UL; i < word_count; i++)
  {
    crc = CRC16_UpdateByte(crc, (Uint8)(pdata[i] >> 8));
    crc = CRC16_UpdateByte(crc, (Uint8)(pdata[i] & 0x00FFU));
  }
  return crc;
}

Uint16 CRC16_Words(const Uint16 *pdata, Uint32 word_count)
{
  return CRC16_WordsUpdate(0xFFFFU, pdata, word_count);
}

Uint32 WordsToPages(Uint32 words)
{
  return ((words + NAND_PAGE_MAIN_WORDS - 1UL) / NAND_PAGE_MAIN_WORDS);
}

Uint32 WordsToPackets(Uint32 words)
{
  return ((words + UART_PACKET_WORDS - 1UL) / UART_PACKET_WORDS);
}

Uint16 CommitPage_IsBlank(const Uint16 *page)
{
  Uint16 i;

  for(i = 0U; i <= SEG_COMMIT_HEAD_CRC_INDEX; i++)
  {
    if(page[i] != 0xFFFFU)
    {
      return 0U;
    }
  }
  return 1U;
}

Uint16 NandPage_IsAllErased(const Uint16 *page, Uint32 word_count)
{
  Uint32 i;

  for(i = 0UL; i < word_count; i++)
  {
    if(page[i] != 0xFFFFU)
    {
      return 0U;
    }
  }
  return 1U;
}

void SkipFailedWriteSegment(void)
{
  Uint32 segs_per_block;
  Uint32 max_segments;

  segs_per_block = Log_SegmentsPerBlock();
  max_segments = Log_MaxSegments();
  if(max_segments == 0UL)
  {
    g_next_seg_idx = 0UL;
    g_pair_pending = 0U;
    return;
  }

  g_pair_pending = 0U;

  if((segs_per_block != 0UL) && ((g_next_seg_idx % segs_per_block) == 0UL))
  {

    g_next_seg_idx += segs_per_block;
  }
  else if((g_next_seg_idx & 1UL) != 0UL)
  {

    g_next_seg_idx++;
  }
  else
  {

    g_next_seg_idx += SEGS_PER_PAIR;
  }

  if(g_next_seg_idx > max_segments)
  {
    g_next_seg_idx = max_segments;
  }

  if(g_dump_seg_idx > g_next_seg_idx)
  {
    g_dump_seg_idx = g_next_seg_idx;
  }
}

Uint16 VerifySegmentData(Uint32 seg_idx, const Uint16 *pdata, Uint32 total_words)
{

  (void)seg_idx;
  (void)pdata;
  (void)total_words;
  return 1U;
}

Uint16 Log_ClearStorage(log_clear_result_t *result)
{
  Uint32 block;
  nand_addr_t addr;
  MT_uint32 marker_p0;
  MT_uint32 marker_p1;
  MT_uint8 marker_ret_p0;
  MT_uint8 marker_ret_p1;
  Uint16 marker_fail_page;

  Log_ClearResultInit(result);

  addr.lun = LOG_START_LUN;
  addr.page = 0UL;
  addr.column = 0UL;

  for(block = LOG_START_BLOCK; block < device_info.blocks_per_lun; block++)
  {
    addr.block = block;
    addr.page = 0UL;
    addr.column = 0UL;

    if(Log_RuntimeBadContains(block) != 0U)
    {
      if(result != (log_clear_result_t *)0)
      {
        result->known_bad_count++;
      }
      continue;
    }

    if(Log_ReadClearBadMarkers(addr,
                               &marker_p0,
                               &marker_p1,
                               &marker_ret_p0,
                               &marker_ret_p1,
                               &marker_fail_page) == 0U)
    {
      if(result != (log_clear_result_t *)0)
      {
        result->fail_reason = LOG_CLEAR_FAIL_MARKER_READ;
        result->block = block;
        result->page = marker_fail_page;
        result->expected = 0x00U;
        result->actual = (marker_fail_page == 0U) ? marker_ret_p0 : marker_ret_p1;
        result->info = addr.block;
      }
      return 0U;
    }

    if(((marker_p0 & 0x000000FFUL) != 0x000000FFUL) ||
       ((marker_p1 & 0x000000FFUL) != 0x000000FFUL))
    {
      if(result != (log_clear_result_t *)0)
      {
        result->known_bad_count++;
      }
      continue;
    }

    NandWriteStatus = NAND_Block_Erase(addr);
    if(NandWriteStatus == NAND_SUCCESS)
    {
      continue;
    }

    if(NandWriteStatus != NAND_ERASE_FAILED)
    {
      if(result != (log_clear_result_t *)0)
      {
        result->fail_reason = LOG_CLEAR_FAIL_ERASE;
        result->block = block;
        result->page = (Uint16)addr.page;
        result->expected = NAND_SUCCESS;
        result->actual = NandWriteStatus;
        result->info = addr.block;
      }
      return 0U;
    }

    NandWriteStatus = NAND_Reset();
    if(NandWriteStatus != NAND_SUCCESS)
    {
      if(result != (log_clear_result_t *)0)
      {
        result->fail_reason = LOG_CLEAR_FAIL_RESET;
        result->block = block;
        result->page = (Uint16)addr.page;
        result->expected = NAND_SUCCESS;
        result->actual = NandWriteStatus;
        result->info = addr.block;
      }
      return 0U;
    }

    NandWriteStatus = NAND_Block_Erase(addr);
    if(NandWriteStatus == NAND_SUCCESS)
    {
      if(result != (log_clear_result_t *)0)
      {
        result->retry_recovered_count++;
      }
      continue;
    }

    if(NandWriteStatus != NAND_ERASE_FAILED)
    {
      if(result != (log_clear_result_t *)0)
      {
        result->fail_reason = LOG_CLEAR_FAIL_ERASE;
        result->block = block;
        result->page = (Uint16)addr.page;
        result->expected = NAND_SUCCESS;
        result->actual = NandWriteStatus;
        result->info = addr.block;
      }
      return 0U;
    }

    if(Log_RegisterRuntimeBad(block) == 0U)
    {
      if(result != (log_clear_result_t *)0)
      {
        result->fail_reason = LOG_CLEAR_FAIL_RUNTIME_MAP;
        result->block = block;
        result->page = (Uint16)addr.page;
        result->expected = 1U;
        result->actual = 0U;
        result->info = addr.block;
      }
      return 0U;
    }

    if(result != (log_clear_result_t *)0)
    {
      result->new_bad_count++;
      result->last_bad_block = block;
    }

    if(Log_PersistBadMarker(addr) == 0U)
    {
      if(result != (log_clear_result_t *)0)
      {
        result->marker_persist_fail_count++;
      }
    }
  }

  g_next_seg_idx = 0UL;
  g_dump_seg_idx = 0UL;
  g_wave_count = 0UL;
  g_next_wave_id = 1UL;
  g_pair_pending = 0U;
  g_pair_seg_a_idx = 0UL;
  g_pair_seg_a_wave_id = 0UL;
  g_pair_seg_a_data_crc = 0U;
  NandWriteStatus = NAND_SUCCESS;
  Log_ResetMapCache();
  return 1U;
}

static Uint16 Log_ReadBlockBadMarkers(Uint32 physical_block,
                                      MT_uint32 *marker0,
                                      MT_uint32 *marker1)
{
  nand_addr_t addr;

  if((marker0 == (MT_uint32 *)0) || (marker1 == (MT_uint32 *)0) ||
     (physical_block >= device_info.blocks_per_lun))
  {
    return 0U;
  }

  addr.lun = LOG_START_LUN;
  addr.block = physical_block;
  addr.column = 0UL;

  *marker0 = 0xFFFFFFFFUL;
  addr.page = 0UL;
  (void)NAND_Read_BadBlockMarker_RawDiag(addr, marker0);
  if(*marker0 == 0xFFFFFFFFUL)
  {
    return 0U;
  }

  *marker1 = 0xFFFFFFFFUL;
  addr.page = 1UL;
  (void)NAND_Read_BadBlockMarker_RawDiag(addr, marker1);
  if(*marker1 == 0xFFFFFFFFUL)
  {
    return 0U;
  }

  return 1U;
}

Uint16 Log_GetHealthStats(log_health_stats_t *stats)
{
  Uint32 block;
  Uint16 runtime_bad;
  Uint16 oob_bad;
  MT_uint32 marker0;
  MT_uint32 marker1;

  if(stats == (log_health_stats_t *)0)
  {
    return 0U;
  }

  Log_HealthStatsInit(stats);

  if((device_info.blocks_per_lun <= LOG_START_BLOCK) ||
     (device_info.blocks_per_lun > LOG_MAX_TRACKED_BLOCKS))
  {
    return 0U;
  }

  stats->total_blocks = device_info.blocks_per_lun - LOG_START_BLOCK;

  for(block = LOG_START_BLOCK; block < device_info.blocks_per_lun; block++)
  {
    runtime_bad = Log_RuntimeBadContains(block);
    if(runtime_bad != 0U)
    {
      stats->runtime_bad_blocks++;
    }

    marker0 = 0xFFFFFFFFUL;
    marker1 = 0xFFFFFFFFUL;

    if(Log_ReadBlockBadMarkers(block, &marker0, &marker1) == 0U)
    {
      stats->marker_read_fail_count++;
      stats->last_marker_read_fail_block = block;

      if(runtime_bad != 0U)
      {
        stats->bad_blocks++;
      }
      else
      {
        stats->unknown_blocks++;
      }

      continue;
    }

    oob_bad =
      ((((marker0 & 0x000000FFUL) != 0x000000FFUL) ||
        ((marker1 & 0x000000FFUL) != 0x000000FFUL)) ? 1U : 0U);

    if(oob_bad != 0U)
    {
      stats->oob_bad_blocks++;
    }

    if((oob_bad != 0U) || (runtime_bad != 0U))
    {
      stats->bad_blocks++;
    }
    else
    {
      stats->good_blocks++;
    }
  }

  if(stats->total_blocks != 0UL)
  {
    stats->health_basis_points =
      (stats->good_blocks * 10000UL) / stats->total_blocks;
  }

  return 1U;
}

static Uint16 Log_MapLogicalBlockToPhysical(Uint32 logical_block,
                                            Uint32 *physical_block)
{
  Uint32 block;
  Uint32 good_count;
  Uint32 skip_count;
  MT_uint32 marker0;
  MT_uint32 marker1;

  if((physical_block == (Uint32 *)0) ||
     (device_info.blocks_per_lun <= LOG_START_BLOCK) ||
     ((LOG_START_BLOCK + logical_block) >= device_info.blocks_per_lun))
  {
    return 0U;
  }

  if(g_map_cache_logical_block == logical_block)
  {
    *physical_block = g_map_cache_physical_block;
    return 1U;
  }

  if((g_map_cache_logical_block != 0xFFFFFFFFUL) &&
     (logical_block > g_map_cache_logical_block))
  {
    good_count = g_map_cache_logical_block + 1UL;
    skip_count = g_map_cache_skip_count;
    block = g_map_cache_physical_block + 1UL;
  }
  else
  {
    good_count = 0UL;
    skip_count = 0UL;
    block = LOG_START_BLOCK;
  }

  for(; block < device_info.blocks_per_lun; block++)
  {
    if(Log_RuntimeBadContains(block) != 0U)
    {
      skip_count++;
      continue;
    }

    if(Log_ReadBlockBadMarkers(block, &marker0, &marker1) == 0U)
    {
      return 0U;
    }

    if(((marker0 & 0x000000FFUL) == 0x000000FFUL) &&
       ((marker1 & 0x000000FFUL) == 0x000000FFUL))
    {
      if(good_count == logical_block)
      {
        *physical_block = block;
        g_map_cache_logical_block = logical_block;
        g_map_cache_physical_block = block;
        g_map_cache_skip_count = skip_count;
        return 1U;
      }
      good_count++;
    }
    else
    {
      skip_count++;
    }
  }

  return 0U;
}

int Save_capture_to_Nand(const Uint16 *pbuf, Uint32 total_words,
                         Uint32 interval_ms, const segment_tv_t *tv, const dual_meta_t *dual)
{
  Uint32 max_segments;
  Uint32 pairs_per_block;
  Uint32 pair_in_block;
  Uint32 i;
  Uint16 data_crc;
  nand_addr_t saddr;

  FlagWrRdOK = 1;
  NandWritePages = 0;
  NandWriteStatus = NAND_SUCCESS;
  Log_SaveRecoveryInit(&g_last_save_recovery);

  if((total_words == 0UL) ||
     (total_words > ADS1278_CAPTURE_WORDS) ||
     ((total_words % ADS1278_FRAME_WORDS) != 0UL))
  {
    FlagWrRdOK = 0;
    NandWriteStatus = NAND_GENERIC_FAIL;
    CaptureFailure(FAIL_SAVE_TOTAL_WORDS, g_next_seg_idx, 0U, 0U,
                   (Uint16)ADS1278_CAPTURE_WORDS, (Uint16)total_words, total_words);
    return 0;
  }

  if(total_words != SEG_WORDS)
  {
    FlagWrRdOK = 0;
    NandWriteStatus = NAND_GENERIC_FAIL;
    CaptureFailure(FAIL_SAVE_TOTAL_WORDS, g_next_seg_idx, 0U, 0U,
                   (Uint16)SEG_WORDS, (Uint16)total_words, total_words);
    return 0;
  }

  pairs_per_block = Log_PairsPerBlock();
  max_segments = Log_MaxSegments();
  if((pairs_per_block == 0UL) || (g_next_seg_idx >= max_segments))
  {
    FlagWrRdOK = 0;
    NandWriteStatus = NAND_GENERIC_FAIL;
    CaptureFailure(FAIL_SAVE_CAPACITY, g_next_seg_idx, 0U, 0U,
                   (Uint16)max_segments, (Uint16)g_next_seg_idx, pairs_per_block);
    return 0;
  }

  if(Log_GetSegAddr(g_next_seg_idx,
                    ((g_next_seg_idx & 1UL) == 0UL) ? 0U : 1U,
                    &saddr) == 0U)
  {
    FlagWrRdOK = 0;
    NandWriteStatus = NAND_GENERIC_FAIL;
    CaptureFailure(FAIL_SAVE_CAPACITY, g_next_seg_idx, 0U, 0U,
                   (Uint16)max_segments, (Uint16)g_next_seg_idx, 0xFFFFFFFFUL);
    return 0;
  }

  data_crc = CRC16_Words(pbuf, total_words);

  if((g_next_seg_idx & 1UL) == 0UL)
  {

    if(g_pair_pending != 0U)
    {

      g_pair_pending = 0U;
      FlagWrRdOK = 0;
      NandWriteStatus = NAND_GENERIC_FAIL;
      CaptureFailure(FAIL_SAVE_PAIR_STATE, g_next_seg_idx, 0U, 0U,
                     (Uint16)g_pair_seg_a_idx, 1U, 0UL);
      return 0;
    }

    pair_in_block = (g_next_seg_idx / SEGS_PER_PAIR) % pairs_per_block;
    if((pair_in_block == 0UL) && (Log_EraseBlockForSegment(g_next_seg_idx) == 0U))
    {
      FlagWrRdOK = 0;
      CaptureFailure(FAIL_SAVE_ERASE, g_next_seg_idx, 0U, 0U, 0U, 0U, pair_in_block);
      return 0;
    }

    for(i = 0UL; i < NAND_PAGE_MAIN_WORDS; i++)
    {
      NAND_PageBuf[i] = pbuf[i];
    }
    if(Log_ProgramPage(g_next_seg_idx, 0U, NAND_PageBuf) == 0U)
    {
      FlagWrRdOK = 0;
      CaptureFailure(FAIL_SAVE_PROGRAM, g_next_seg_idx, 0U, 0U, 0U, 0U, 0UL);
      return 0;
    }

    for(i = 0UL; i < SEG_TAIL_WORDS; i++)
    {
      g_pair_tail_a[i] = pbuf[PAIR_FIRST_PAGE_WORDS + i];
    }
    BuildCommitRecord((Uint16 *)&g_pair_tail_a[SEG_TAIL_WORDS],
                      g_next_seg_idx, g_next_wave_id,
                      total_words, interval_ms, data_crc);
    BuildSegmentTVRecord(g_pair_tv_a, g_next_seg_idx, g_next_wave_id, tv);
    WriteDual(g_pair_dual_a, dual, data_crc);

    g_pair_seg_a_idx = g_next_seg_idx;
    g_pair_seg_a_wave_id = g_next_wave_id;
    g_pair_seg_a_data_crc = data_crc;
    g_pair_pending = 1U;
  }
  else
  {

    if((g_pair_pending == 0U) || ((g_pair_seg_a_idx + 1UL) != g_next_seg_idx))
    {
      g_pair_pending = 0U;
      FlagWrRdOK = 0;
      NandWriteStatus = NAND_GENERIC_FAIL;
      CaptureFailure(FAIL_SAVE_PAIR_STATE, g_next_seg_idx, 1U, 0U,
                     (Uint16)g_pair_seg_a_idx, (Uint16)g_pair_pending, 0UL);
      return 0;
    }

    for(i = 0UL; i < NAND_PAGE_MAIN_WORDS; i++)
    {
      NAND_PageBuf[i] = pbuf[i];
    }
    if(Log_ProgramPage(g_next_seg_idx, 1U, NAND_PageBuf) == 0U)
    {
      g_pair_pending = 0U;
      FlagWrRdOK = 0;
      CaptureFailure(FAIL_SAVE_PROGRAM, g_next_seg_idx, 1U, 0U, 0U, 0U, 0UL);
      return 0;
    }

    for(i = 0UL; i < NAND_PAGE_MAIN_WORDS; i++)
    {
      NAND_PageBuf[i] = 0xFFFFU;
    }
    for(i = 0UL; i < (SEG_TAIL_WORDS + SEG_COMMIT_RECORD_WORDS); i++)
    {
      NAND_PageBuf[SEG_A_TAIL_OFFSET + i] = g_pair_tail_a[i];
    }
    for(i = 0UL; i < SEG_TAIL_WORDS; i++)
    {
      NAND_PageBuf[SEG_B_TAIL_OFFSET + i] = pbuf[PAIR_FIRST_PAGE_WORDS + i];
    }
    BuildCommitRecord(&NAND_PageBuf[SEG_B_COMMIT_OFFSET],
                      g_next_seg_idx, g_next_wave_id,
                      total_words, interval_ms, data_crc);
    for(i = 0UL; i < SEG_TV_RECORD_WORDS; i++)
    {
      NAND_PageBuf[SEG_A_TV_OFFSET + i] = g_pair_tv_a[i];
    }
    BuildSegmentTVRecord(&NAND_PageBuf[SEG_B_TV_OFFSET],
                         g_next_seg_idx, g_next_wave_id, tv);
    for(i=0UL; i<DUAL_WORDS; ++i) NAND_PageBuf[DUAL_OFFSET+i]=g_pair_dual_a[i];
    WriteDual(&NAND_PageBuf[DUAL_OFFSET+DUAL_WORDS],dual,data_crc);

    if(Log_ProgramPage(g_next_seg_idx, PAIR_TAIL_PAGE_INDEX, NAND_PageBuf) == 0U)
    {
      g_pair_pending = 0U;
      FlagWrRdOK = 0;
      CaptureFailure(FAIL_SAVE_COMMIT_PROGRAM, g_next_seg_idx, PAIR_TAIL_PAGE_INDEX,
                     0U, 0U, 0U, 0UL);
      return 0;
    }

    g_pair_pending = 0U;
  }

  g_next_seg_idx++;
  g_wave_count++;
  g_next_wave_id++;
  return 1;
}

Uint32 Log_PairsPerBlock(void)
{
  if(device_info.pages_per_block < PAIR_PAGES)
  {
    return 0UL;
  }

  return (device_info.pages_per_block / PAIR_PAGES);
}

Uint32 Log_SegmentsPerBlock(void)
{
  return (Log_PairsPerBlock() * SEGS_PER_PAIR);
}

Uint32 Log_MaxSegments(void)
{
  Uint32 segs_per_block;

  segs_per_block = Log_SegmentsPerBlock();
  if((segs_per_block == 0UL) || (device_info.blocks_per_lun <= LOG_START_BLOCK))
  {
    return 0UL;
  }

  return ((device_info.blocks_per_lun - LOG_START_BLOCK) * segs_per_block);
}

Uint16 Log_CheckGeometry(void)
{
  if(device_info.data_bytes_per_page != NAND_PAGE_MAIN_BYTES)
  {
    return 0U;
  }

  if(device_info.spare_bytes_per_page != 448UL)
  {
    return 0U;
  }

  if(device_info.pages_per_block != 128UL)
  {
    return 0U;
  }

  if(device_info.blocks_per_lun != 4096UL)
  {
    return 0U;
  }

  if(device_info.luns_per_ce != 1U)
  {
    return 0U;
  }

  if(device_info.num_addr_cycles != 0x23U)
  {
    return 0U;
  }

  return 1U;
}

Uint16 Log_GetSegAddr(Uint32 seg_idx, Uint16 page_in_slot, nand_addr_t *addr)
{
  Uint32 pairs_per_block;
  Uint32 pair_idx;
  Uint32 logical_block;
  Uint32 physical_block;
  Uint32 pair_in_block;
  Uint32 page_base;

  pairs_per_block = Log_PairsPerBlock();
  if((addr == (nand_addr_t *)0) ||
     (pairs_per_block == 0UL) ||
     (page_in_slot >= PAIR_PAGES))
  {
    return 0U;
  }

  pair_idx = seg_idx / SEGS_PER_PAIR;
  logical_block = pair_idx / pairs_per_block;
  pair_in_block = pair_idx % pairs_per_block;

  if(Log_MapLogicalBlockToPhysical(logical_block, &physical_block) == 0U)
  {
    return 0U;
  }

  page_base = pair_in_block * PAIR_PAGES;
  addr->lun = LOG_START_LUN;
  addr->block = physical_block;
  addr->page = page_base + page_in_slot;
  addr->column = 0UL;
  return 1U;
}

Uint16 Log_ReadPage(Uint32 seg_idx, Uint16 page_in_slot, Uint16 *page_buf)
{
  nand_addr_t addr;

  if(Log_GetSegAddr(seg_idx, page_in_slot, &addr) == 0U)
  {
    return 0U;
  }

  NandWriteStatus = NAND_Page_Read(addr, (flash_width *)page_buf, NAND_PAGE_MAIN_BYTES);
  if(NandWriteStatus != NAND_SUCCESS)
  {
    return 0U;
  }

  return 1U;
}

Uint16 Log_ProgramPage(Uint32 seg_idx, Uint16 page_in_slot, Uint16 *page_buf)
{
  nand_addr_t addr;
#if NAND_STRICT_VERIFY_ENABLE
  Uint16 i;
#endif

  if(Log_GetSegAddr(seg_idx, page_in_slot, &addr) == 0U)
  {
    NandWriteStatus = NAND_GENERIC_FAIL;
    return 0U;
  }

  NandWriteStatus = NAND_Page_Program(addr, (flash_width *)page_buf, NAND_PAGE_MAIN_BYTES);
  if(NandWriteStatus != NAND_SUCCESS)
  {
    return 0U;
  }

#if NAND_STRICT_VERIFY_ENABLE
  NandWriteStatus = NAND_Page_Read(addr, (flash_width *)NAND_VerifyPageBuf, NAND_PAGE_MAIN_BYTES);
  if(NandWriteStatus != NAND_SUCCESS)
  {
    return 0U;
  }

  for(i = 0U; i < NAND_PAGE_MAIN_WORDS; i++)
  {
    if(NAND_VerifyPageBuf[i] != page_buf[i])
    {
      NandWriteStatus = NAND_GENERIC_FAIL;
      return 0U;
    }
  }
#endif

  NandWritePages++;
  return 1U;
}

Uint16 Log_EraseBlockForSegment(Uint32 seg_idx)
{
  nand_addr_t addr;
  Uint32 candidate_count;

  if(device_info.blocks_per_lun <= LOG_START_BLOCK)
  {
    NandWriteStatus = NAND_GENERIC_FAIL;
    return 0U;
  }

  candidate_count = device_info.blocks_per_lun - LOG_START_BLOCK;

  while(candidate_count != 0UL)
  {
    candidate_count--;

    if(Log_GetSegAddr(seg_idx, 0U, &addr) == 0U)
    {
      NandWriteStatus = NAND_GENERIC_FAIL;
      return 0U;
    }

    addr.page = 0UL;
    addr.column = 0UL;
    NandWriteStatus = NAND_Block_Erase(addr);
    if(NandWriteStatus == NAND_SUCCESS)
    {
      return 1U;
    }

    if(NandWriteStatus != NAND_ERASE_FAILED)
    {
      return 0U;
    }

    NandWriteStatus = NAND_Reset();
    if(NandWriteStatus != NAND_SUCCESS)
    {
      return 0U;
    }

    NandWriteStatus = NAND_Block_Erase(addr);
    if(NandWriteStatus == NAND_SUCCESS)
    {
      g_last_save_recovery.retry_recovered_count++;
      return 1U;
    }

    if(NandWriteStatus != NAND_ERASE_FAILED)
    {
      return 0U;
    }

    if(Log_RegisterRuntimeBad(addr.block) == 0U)
    {
      NandWriteStatus = NAND_GENERIC_FAIL;
      return 0U;
    }

    g_last_save_recovery.new_bad_count++;
    g_last_save_recovery.last_bad_block = addr.block;

    if(Log_PersistBadMarker(addr) == 0U)
    {
      g_last_save_recovery.marker_persist_fail_count++;
    }
  }

  NandWriteStatus = NAND_GENERIC_FAIL;
  return 0U;
}

void Commit_SetU32(Uint16 *page, Uint16 index, Uint32 value)
{
  page[index] = (Uint16)(value & 0xFFFFUL);
  page[index + 1U] = (Uint16)((value >> 16) & 0xFFFFUL);
}

Uint32 Commit_GetU32(const Uint16 *page, Uint16 index)
{
  Uint32 value;

  value = (Uint32)page[index];
  value |= ((Uint32)page[index + 1U] << 16);
  return value;
}

/* 温压CRC先计入段序号和波形ID，再计入记录前六字。 */
static Uint16 SegmentTVRecordCRC(const Uint16 *record, Uint32 seg_idx,
                                 Uint32 wave_id)
{
  Uint16 identity[4];
  Uint16 crc;

  Commit_SetU32(identity, 0U, seg_idx);
  Commit_SetU32(identity, 2U, wave_id);
  crc = CRC16_Words(identity, 4UL);
  return CRC16_WordsUpdate(crc, record, SEG_TV_CRC_INDEX);
}

static void BuildSegmentTVRecord(Uint16 *record, Uint32 seg_idx, Uint32 wave_id,
                                 const segment_tv_t *tv)
{
  record[SEG_TV_MAGIC_INDEX] = SEG_TV_MAGIC;
  record[SEG_TV_BATTERY_INDEX] = tv->battery_mv;
  record[SEG_TV_TEMPERATURE_INDEX] = tv->temperature_raw;
  record[SEG_TV_FLAGS_INDEX] = tv->flags;
  Commit_SetU32(record, SEG_TV_SAMPLED_MS_INDEX, tv->sampled_ms);
  record[SEG_TV_CRC_INDEX] = SegmentTVRecordCRC(record, seg_idx, wave_id);
}

static void ReadSegmentTVRecord(const Uint16 *record, segment_meta_t *meta)
{
  Uint16 flags = record[SEG_TV_FLAGS_INDEX];

  if((record[SEG_TV_MAGIC_INDEX] != SEG_TV_MAGIC) ||
     ((flags != 0U) && (flags != SEG_TV_VALID_FLAG)) ||
     ((flags == 0U) && ((record[SEG_TV_BATTERY_INDEX] != 0U) ||
                        (record[SEG_TV_TEMPERATURE_INDEX] != 0U))) ||
     (record[SEG_TV_CRC_INDEX] !=
        SegmentTVRecordCRC(record, meta->seg_idx, meta->wave_id)))
  {
    return;
  }

  meta->tv.battery_mv = record[SEG_TV_BATTERY_INDEX];
  meta->tv.temperature_raw = record[SEG_TV_TEMPERATURE_INDEX];
  meta->tv.flags = flags;
  meta->tv.sampled_ms = Commit_GetU32(record, SEG_TV_SAMPLED_MS_INDEX);
  meta->tv.crc = record[SEG_TV_CRC_INDEX];
  meta->tv_present = 1U;
}

void BuildCommitRecord(Uint16 *record, Uint32 seg_idx, Uint32 wave_id,
                       Uint32 total_words, Uint32 interval_ms,
                       Uint16 data_crc)
{
  Uint16 i;
  Uint32 points;
  Uint32 data_pages;
  Uint32 packet_count;

  points = total_words / ADS1278_FRAME_WORDS;
  data_pages = WordsToPages(total_words);
  packet_count = WordsToPackets(total_words);

  for(i = 0U; i < (Uint16)SEG_COMMIT_RECORD_WORDS; i++)
  {
    record[i] = 0xFFFFU;
  }
  Commit_SetU32(record, SEG_COMMIT_MAGIC_INDEX, SEG_MAGIC);
  record[SEG_COMMIT_VERSION_INDEX] = SEG_VERSION;
  record[SEG_COMMIT_VALID_INDEX] = SEG_VALID_FLAG;
  Commit_SetU32(record, SEG_COMMIT_SEQ_INDEX, seg_idx);
  Commit_SetU32(record, SEG_COMMIT_POINTS_INDEX, points);
  record[SEG_COMMIT_FRAME_INDEX] = (Uint16)ADS1278_FRAME_WORDS;
  Commit_SetU32(record, SEG_COMMIT_TOTAL_INDEX, total_words);
  record[SEG_COMMIT_PAGES_INDEX] = (Uint16)data_pages;
  Commit_SetU32(record, SEG_COMMIT_PACKETS_INDEX, packet_count);
  Commit_SetU32(record, SEG_COMMIT_INTERVAL_INDEX, interval_ms);
  Commit_SetU32(record, SEG_COMMIT_WAVE_ID_INDEX, wave_id);
  record[SEG_COMMIT_DATA_CRC_INDEX] = data_crc;
  record[SEG_COMMIT_CHANNEL_GROUP_INDEX] = (Uint16)ADS1278_CHANNEL_GROUP;
  record[SEG_COMMIT_HEAD_CRC_INDEX] = CRC16_Words(record, SEG_COMMIT_HEAD_CRC_INDEX);
}

Uint16 ReadSegmentMetaFromPage(const Uint16 *page, Uint32 seg_idx,
                               segment_meta_t *meta)
{
  Uint32 calc_pages;
  Uint32 calc_packets;

  if(CommitPage_IsBlank(page) != 0U)
  {
    return 0U;
  }

  if(Commit_GetU32(page, SEG_COMMIT_MAGIC_INDEX) != SEG_MAGIC)
  {
    return 0U;
  }

  if(page[SEG_COMMIT_VERSION_INDEX] != SEG_VERSION)
  {
    return 0U;
  }

  if(page[SEG_COMMIT_VALID_INDEX] != SEG_VALID_FLAG)
  {
    return 0U;
  }

  if(Commit_GetU32(page, SEG_COMMIT_SEQ_INDEX) != seg_idx)
  {
    return 0U;
  }

  if(page[SEG_COMMIT_HEAD_CRC_INDEX] != CRC16_Words(page, SEG_COMMIT_HEAD_CRC_INDEX))
  {
    return 0U;
  }

  memset(meta, 0, sizeof(segment_meta_t));
  meta->seg_idx = seg_idx;
  meta->points = Commit_GetU32(page, SEG_COMMIT_POINTS_INDEX);
  meta->frame_words = page[SEG_COMMIT_FRAME_INDEX];
  meta->total_words = Commit_GetU32(page, SEG_COMMIT_TOTAL_INDEX);
  meta->data_pages = (Uint32)page[SEG_COMMIT_PAGES_INDEX];
  meta->packet_count = Commit_GetU32(page, SEG_COMMIT_PACKETS_INDEX);
  meta->interval_ms = Commit_GetU32(page, SEG_COMMIT_INTERVAL_INDEX);
  meta->wave_id = Commit_GetU32(page, SEG_COMMIT_WAVE_ID_INDEX);
  meta->data_crc = page[SEG_COMMIT_DATA_CRC_INDEX];
  meta->channel_group = page[SEG_COMMIT_CHANNEL_GROUP_INDEX];

  if(meta->frame_words != (Uint16)ADS1278_FRAME_WORDS)
  {
    return 0U;
  }

  if((meta->points == 0UL) || (meta->total_words == 0UL))
  {
    return 0U;
  }

  if(meta->total_words != (meta->points * (Uint32)meta->frame_words))
  {
    return 0U;
  }

  if((meta->total_words > SEG_WORDS) ||
     ((meta->total_words % ADS1278_FRAME_WORDS) != 0UL))
  {
    return 0U;
  }

  calc_pages = WordsToPages(meta->total_words);
  calc_packets = WordsToPackets(meta->total_words);
  if((meta->data_pages != calc_pages) ||
     (meta->data_pages > SEG_DATA_PAGES))
  {
    return 0U;
  }
  meta->packet_count = calc_packets;

  if(meta->wave_id == 0UL)
  {
    return 0U;
  }

  return 1U;
}

Uint32 Log_GetScanHolePairCount(void)
{
  return g_scan_hole_pair_count;
}

Uint32 Log_GetScanLastHoleSegment(void)
{
  return g_scan_last_hole_seg;
}

Uint16 ReadSegmentMeta(Uint32 seg_idx, segment_meta_t *meta)
{
  Uint32 commit_offset;
  Uint32 tv_offset;

  if(Log_ReadPage(seg_idx, PAIR_TAIL_PAGE_INDEX, NAND_PageBuf) == 0U)
  {
    return 0U;
  }

  if((seg_idx & 1UL) != 0UL)
  {
    commit_offset = SEG_B_COMMIT_OFFSET;
    tv_offset = SEG_B_TV_OFFSET;
  }
  else
  {
    commit_offset = SEG_A_COMMIT_OFFSET;
    tv_offset = SEG_A_TV_OFFSET;
  }
  if(ReadSegmentMetaFromPage(&NAND_PageBuf[commit_offset], seg_idx, meta) == 0U)
  {
    return 0U;
  }

  ReadSegmentTVRecord(&NAND_PageBuf[tv_offset], meta);
  ReadDual(&NAND_PageBuf[DUAL_OFFSET + (seg_idx&1UL)*DUAL_WORDS],meta);
  return 1U;
}

int Scan_next_segment(void)
{
  Uint32 pair_seg_idx;
  Uint32 last_used_end;
  Uint32 max_segments;
  Uint16 a_valid;
  Uint16 b_valid;
  Uint16 b_exists;
  Uint16 pair_used;
  Uint16 tail_erased;
  segment_meta_t meta_a;
  segment_meta_t meta_b;

  g_wave_count = 0UL;
  g_next_wave_id = 1UL;
  g_pair_pending = 0U;
  g_scan_hole_pair_count = 0UL;
  g_scan_last_hole_seg = 0xFFFFFFFFUL;
  last_used_end = 0UL;
  max_segments = Log_MaxSegments();
  if(max_segments == 0UL)
  {
    NandWriteStatus = NAND_GENERIC_FAIL;
    CaptureFailure(FAIL_SCAN_CAPACITY, 0UL, 0U, 0U, 0U, 0U, 0UL);
    return 0;
  }

  for(pair_seg_idx = 0UL;
      pair_seg_idx < max_segments;
      pair_seg_idx += SEGS_PER_PAIR)
  {
    if(Log_ReadPage(pair_seg_idx, PAIR_TAIL_PAGE_INDEX, NAND_PageBuf) == 0U)
    {
      CaptureFailure(FAIL_SCAN_READ_PAGE,
                     pair_seg_idx,
                     PAIR_TAIL_PAGE_INDEX,
                     0U,
                     0U,
                     0U,
                     0UL);
      g_next_seg_idx = last_used_end;
      return 1;
    }

    tail_erased = NandPage_IsAllErased(NAND_PageBuf,
                                       NAND_PAGE_MAIN_WORDS);
    a_valid = ReadSegmentMetaFromPage(&NAND_PageBuf[SEG_A_COMMIT_OFFSET],
                                      pair_seg_idx,
                                      &meta_a);

    b_exists = (((pair_seg_idx + 1UL) < max_segments) ? 1U : 0U);
    b_valid = 0U;
    if(b_exists != 0U)
    {
      b_valid = ReadSegmentMetaFromPage(&NAND_PageBuf[SEG_B_COMMIT_OFFSET],
                                        pair_seg_idx + 1UL,
                                        &meta_b);
    }

    pair_used = ((a_valid != 0U) ||
                 (b_valid != 0U) ||
                 (tail_erased == 0U)) ? 1U : 0U;

    if(pair_used == 0U)
    {
      if(Log_ReadPage(pair_seg_idx, 0U, NAND_PageBuf) == 0U)
      {
        CaptureFailure(FAIL_SCAN_READ_PAGE,
                       pair_seg_idx,
                       0U,
                       0U,
                       0U,
                       0U,
                       0UL);
        g_next_seg_idx = last_used_end;
        return 1;
      }

      if(NandPage_IsAllErased(NAND_PageBuf,
                              NAND_PAGE_MAIN_WORDS) == 0U)
      {
        pair_used = 1U;
      }
    }

    if((pair_used == 0U) && (b_exists != 0U))
    {
      if(Log_ReadPage(pair_seg_idx, 1U, NAND_PageBuf) == 0U)
      {
        CaptureFailure(FAIL_SCAN_READ_PAGE,
                       pair_seg_idx,
                       1U,
                       0U,
                       0U,
                       0U,
                       0UL);
        g_next_seg_idx = last_used_end;
        return 1;
      }

      if(NandPage_IsAllErased(NAND_PageBuf, NAND_PAGE_MAIN_WORDS) == 0U)
      {
        pair_used = 1U;
      }
    }

    if(pair_used == 0U)
    {
      break;
    }

    last_used_end = pair_seg_idx + SEGS_PER_PAIR;
    if(last_used_end > max_segments)
    {
      last_used_end = max_segments;
    }

    if(a_valid != 0U)
    {
      g_wave_count++;
      if(meta_a.wave_id >= g_next_wave_id)
      {
        g_next_wave_id = meta_a.wave_id + 1UL;
      }
    }

    if(b_valid != 0U)
    {
      g_wave_count++;
      if(meta_b.wave_id >= g_next_wave_id)
      {
        g_next_wave_id = meta_b.wave_id + 1UL;
      }
    }

    if((a_valid == 0U) ||
       ((b_exists != 0U) && (b_valid == 0U)))
    {
      g_scan_hole_pair_count++;
      g_scan_last_hole_seg = pair_seg_idx;
    }
  }

  g_next_seg_idx = last_used_end;
  return 1;
}
