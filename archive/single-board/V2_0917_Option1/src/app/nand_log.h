#ifndef NAND_LOG_H_
#define NAND_LOG_H_

#include "DSP28x_Project.h"
#include "ads1278_capture.h"
#include "nand_MT29F_lld.h"

#define NAND_PAGE_MAIN_BYTES       8192UL
#define NAND_PAGE_MAIN_WORDS       (NAND_PAGE_MAIN_BYTES / 2U)
#define NAND_PAGE_BUFFER_WORDS     NAND_PAGE_MAIN_WORDS
#define PAIR_PAGES                 3UL
#define SEGS_PER_PAIR              2UL
#define PAIR_FIRST_PAGE_WORDS      NAND_PAGE_MAIN_WORDS
#define SEG_TAIL_WORDS             (SEG_WORDS - PAIR_FIRST_PAGE_WORDS)
#define SEG_DATA_PAGES             2UL
#define PAIR_TAIL_PAGE_INDEX       2U
#define LOG_START_LUN              0UL
#define LOG_START_BLOCK            4UL
#define NAND_STRICT_VERIFY_ENABLE  0U
#define LOG_MAX_TRACKED_BLOCKS     4096UL
#define LOG_RUNTIME_BAD_WORD_BITS  16UL
#define LOG_RUNTIME_BAD_BITMAP_WORDS \
  ((LOG_MAX_TRACKED_BLOCKS + LOG_RUNTIME_BAD_WORD_BITS - 1UL) / \
   LOG_RUNTIME_BAD_WORD_BITS)

#define UART_PACKET_POINTS         16U
#define UART_PACKET_WORDS          (UART_PACKET_POINTS * (Uint16)ADS1278_FRAME_WORDS)
#define SEG_PACKET_COUNT           ((SEG_WORDS + UART_PACKET_WORDS - 1UL) / UART_PACKET_WORDS)
#define FAIL_SAVE_TOTAL_WORDS      1U
#define FAIL_SAVE_CAPACITY         2U
#define FAIL_SAVE_ERASE            3U
#define FAIL_SAVE_PROGRAM          4U
#define FAIL_SAVE_COMMIT_PROGRAM   5U
#define FAIL_SCAN_CAPACITY         15U
#define FAIL_SCAN_READ_PAGE        16U
#define FAIL_SAVE_PAIR_STATE       18U

#define SEG_MAGIC                  0x53454731UL
#define SEG_VERSION                0x0005U
#define SEG_VALID_FLAG             0xA55AU
#define SEG_COMMIT_MAGIC_INDEX     0U
#define SEG_COMMIT_VERSION_INDEX   2U
#define SEG_COMMIT_VALID_INDEX     3U
#define SEG_COMMIT_SEQ_INDEX       4U
#define SEG_COMMIT_POINTS_INDEX    6U
#define SEG_COMMIT_FRAME_INDEX     8U
#define SEG_COMMIT_TOTAL_INDEX     9U
#define SEG_COMMIT_PAGES_INDEX     11U
#define SEG_COMMIT_PACKETS_INDEX   12U
#define SEG_COMMIT_INTERVAL_INDEX  14U
#define SEG_COMMIT_WAVE_ID_INDEX   16U
#define SEG_COMMIT_DATA_CRC_INDEX  18U
#define SEG_COMMIT_CHANNEL_GROUP_INDEX 19U
#define SEG_COMMIT_HEAD_CRC_INDEX  20U
#define SEG_COMMIT_RECORD_WORDS    (SEG_COMMIT_HEAD_CRC_INDEX + 1UL)

#define SEG_A_TAIL_OFFSET          0UL
#define SEG_A_COMMIT_OFFSET        SEG_TAIL_WORDS
#define SEG_B_TAIL_OFFSET          (SEG_A_COMMIT_OFFSET + SEG_COMMIT_RECORD_WORDS)
#define SEG_B_COMMIT_OFFSET        (SEG_B_TAIL_OFFSET + SEG_TAIL_WORDS)
#if ((SEG_B_COMMIT_OFFSET + SEG_COMMIT_RECORD_WORDS) > NAND_PAGE_MAIN_WORDS)
#error "Packed pair tail page does not fit (seg B commit exceeds page boundary)"
#endif

typedef struct
{
  Uint32 seg_idx;
  Uint32 wave_id;
  Uint32 points;
  Uint16 frame_words;
  Uint16 channel_group;
  Uint32 total_words;
  Uint32 data_pages;
  Uint32 packet_count;
  Uint32 interval_ms;
  Uint16 data_crc;
} segment_meta_t;

#define LOG_CLEAR_FAIL_NONE        0U
#define LOG_CLEAR_FAIL_MARKER_READ 1U
#define LOG_CLEAR_FAIL_ERASE       2U
#define LOG_CLEAR_FAIL_RESET       3U
#define LOG_CLEAR_FAIL_RUNTIME_MAP 4U

typedef struct
{
  Uint16 fail_reason;
  Uint32 block;
  Uint16 page;
  Uint16 expected;
  Uint16 actual;
  Uint32 info;
  Uint32 known_bad_count;
  Uint32 new_bad_count;
  Uint32 retry_recovered_count;
  Uint32 marker_persist_fail_count;
  Uint32 last_bad_block;
} log_clear_result_t;

typedef struct
{
  Uint32 total_blocks;
  Uint32 good_blocks;
  Uint32 bad_blocks;
  Uint32 oob_bad_blocks;
  Uint32 runtime_bad_blocks;
  Uint32 unknown_blocks;
  Uint32 marker_read_fail_count;
  Uint32 health_basis_points;
  Uint32 last_marker_read_fail_block;
} log_health_stats_t;

typedef struct
{
  Uint32 new_bad_count;
  Uint32 retry_recovered_count;
  Uint32 marker_persist_fail_count;
  Uint32 last_bad_block;
} log_save_recovery_t;

Uint32 Log_PairsPerBlock(void);
Uint32 Log_SegmentsPerBlock(void);
Uint32 Log_MaxSegments(void);
void Log_RuntimeBadInit(void);
Uint16 Log_CheckGeometry(void);
Uint16 Log_GetSegAddr(Uint32 seg_idx, Uint16 page_in_slot, nand_addr_t *addr);
Uint16 Log_ReadPage(Uint32 seg_idx, Uint16 page_in_slot, Uint16 *page_buf);
Uint16 Log_ProgramPage(Uint32 seg_idx, Uint16 page_in_slot, Uint16 *page_buf);
Uint16 Log_EraseBlockForSegment(Uint32 seg_idx);
void Log_GetLastSaveRecovery(log_save_recovery_t *result);
void Commit_SetU32(Uint16 *page, Uint16 index, Uint32 value);
Uint32 Commit_GetU32(const Uint16 *page, Uint16 index);
void BuildCommitRecord(Uint16 *record, Uint32 seg_idx, Uint32 wave_id,
                       Uint32 total_words, Uint32 interval_ms,
                       Uint16 data_crc);
Uint16 ReadSegmentMetaFromPage(const Uint16 *page, Uint32 seg_idx,
                               segment_meta_t *meta);
Uint16 ReadSegmentMeta(Uint32 seg_idx, segment_meta_t *meta);
Uint32 Log_GetScanHolePairCount(void);
Uint32 Log_GetScanLastHoleSegment(void);
int Scan_next_segment(void);
Uint16 CRC16_WordsUpdate(Uint16 crc, const Uint16 *pdata, Uint32 word_count);
Uint16 CRC16_Words(const Uint16 *pdata, Uint32 word_count);
Uint32 WordsToPages(Uint32 words);
Uint32 WordsToPackets(Uint32 words);
Uint16 CommitPage_IsBlank(const Uint16 *page);
Uint16 NandPage_IsAllErased(const Uint16 *page, Uint32 word_count);
void SkipFailedWriteSegment(void);
Uint16 VerifySegmentData(Uint32 seg_idx, const Uint16 *pdata, Uint32 total_words);
int Save_capture_to_Nand(const Uint16 *pbuf, Uint32 total_words,
                         Uint32 interval_ms);
Uint16 Log_ClearStorage(log_clear_result_t *result);
Uint16 Log_GetHealthStats(log_health_stats_t *stats);

#endif
