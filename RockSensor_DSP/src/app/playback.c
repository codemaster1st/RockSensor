#include "playback.h"
#include "nand_log.h"
#include "rs485_wave.h"
#include <string.h>

#define PLAYBACK_SEGMENT_RX_GAP_MS 20U
#define PLAYBACK_RX_POLL_US        100U
#define RUNTIME_RECOVER_ENABLE     1U
#define FAIL_DUMP_READY            9U
#define FAIL_DUMP_TOTAL_PAGES      10U
#define FAIL_DUMP_READ_PAGE        11U
#define FAIL_DUMP_PACKET_MISMATCH  12U
#define FAIL_DUMP_VERIFY_COUNT     13U
#define FAIL_DUMP_DATA_CRC         14U

extern volatile Uint16 NandWriteStatus;
extern volatile Uint32 g_next_seg_idx;
extern volatile Uint32 g_dump_seg_idx;
extern volatile Uint32 g_wave_count;
extern volatile Uint16 g_stop_request;
extern volatile Uint16 g_fail_code;
extern volatile app_state_t g_app_state;
extern volatile Uint16 ADS1278_WrPage[ADS1278_CAPTURE_WORDS];
extern Uint16 ADS1278_TxPacket[UART_PACKET_WORDS];
extern Uint16 NAND_PageBuf[NAND_PAGE_BUFFER_WORDS];

extern void ServiceCommandRx(void);
extern void CaptureFailure(Uint16 code, Uint32 seg_idx, Uint16 page, Uint16 word,
                           Uint16 expected, Uint16 actual, Uint32 info);
extern void SEND_DATA_PACKET(const Uint16 *pdata,
                             Uint16 sample_count,
                             Uint32 seg_idx,
                             Uint32 wave_id,
                             Uint32 packet_index,
                             Uint32 packet_count,
                             Uint32 total_words,
                             Uint32 total_points,
                             Uint32 sample_index,
                             Uint16 data_crc);
extern void AppSendHex32(Uint32 v);

static char *AppendPlaybackHexField(char *out, const char *tag,
                                    Uint32 value, Uint16 digits)
{
  static const char hex[] = "0123456789ABCDEF";

  while(*tag != '\0')
  {
    *out++ = *tag++;
  }
  while(digits != 0U)
  {
    digits--;
    *out++ = hex[(Uint16)((value >> (digits * 4U)) & 0x0FUL)];
  }
  return out;
}

/* 波形首包前发送带段标识和校验的历史温压，段结束仍直接进入停止窗口。 */
static void SendSegmentTemVol(const segment_meta_t *meta)
{
  char line[70];  /* SEGTV 固定 69 个字符（含 CRLF），再存字符串结束符。 */
  char *out;

  out = AppendPlaybackHexField(line, "SEGTV S=", meta->seg_idx, 8U);
  out = AppendPlaybackHexField(out, " W=", meta->wave_id, 8U);
  out = AppendPlaybackHexField(out, " V=", (Uint32)meta->tv.battery_mv, 4U);
  out = AppendPlaybackHexField(out, " T=", (Uint32)meta->tv.temperature_raw, 4U);
  out = AppendPlaybackHexField(out, " F=", (Uint32)meta->tv.flags, 4U);
  out = AppendPlaybackHexField(out, " MS=", meta->tv.sampled_ms, 8U);
  out = AppendPlaybackHexField(out, " C=", (Uint32)meta->tv.crc, 4U);
  *out++ = '\r';
  *out++ = '\n';
  *out = '\0';
  AppSendStringRs485(line);
}

Uint16 VerifyTxPacketWords(const Uint16 *packet, const volatile Uint16 *expected, Uint16 word_count)
{
#if NAND_STRICT_VERIFY_ENABLE
  Uint16 i;

  for(i = 0U; i < word_count; i++)
  {
    if(packet[i] != expected[i])
    {
      NandWriteStatus = NAND_GENERIC_FAIL;
      return 0U;
    }
  }

  return 1U;
#else
  (void)packet;
  (void)expected;
  (void)word_count;
  return 1U;
#endif
}

void SkipFailedDumpSegment(void)
{
  if(g_dump_seg_idx < g_next_seg_idx)
  {
    g_dump_seg_idx++;
  }
}

Uint16 ServicePlaybackRxWindow(Uint16 window_ms)
{
  Uint32 start_ms;
  Uint32 poll_guard;

  AppRs485RxMode();
  start_ms = CpuTimer0.Count;
  /* Timer0计量整个窗口，包括命令处理耗时。
   * 定时器停止时仍可由轮询上限退出；轮询次数不作为时间基准。 */
  poll_guard = ((Uint32)window_ms *
                (1000UL / (Uint32)PLAYBACK_RX_POLL_US)) + 1UL;
  while(((Uint32)(CpuTimer0.Count - start_ms) < (Uint32)window_ms) &&
        (poll_guard != 0UL))
  {
    ServiceCommandRx();
    if(g_stop_request != 0U)
    {
      return 1U;
    }
    DELAY_US(PLAYBACK_RX_POLL_US);
    poll_guard--;
  }

  ServiceCommandRx();
  if(g_stop_request != 0U)
  {
    return 1U;
  }

  return 0U;
}

int Send_capture_from_Nand(Uint32 total_words, Uint8 channel_offset)
{
  Uint16 chunk_idx;
  Uint16 i;
  Uint16 page_in_pair;
  Uint16 chunk_words;
  Uint16 chunk_offset;
  Uint16 packet_fill;
  Uint16 samples_this_packet;
  Uint16 is_b;
  Uint16 verify_live_segment;
  Uint16 calculated_data_crc;
  Uint32 stream_word;
  Uint32 packet_count;
  Uint32 seg_idx;
  Uint32 verify_next_word;
  segment_meta_t meta;

  (void)channel_offset;

  if(g_dump_seg_idx >= g_next_seg_idx)
  {
    return 1;
  }

  seg_idx = g_dump_seg_idx;
  if(ReadSegmentMeta(seg_idx, &meta) == 0U)
  {
    CaptureFailure(FAIL_DUMP_READY, seg_idx, PAIR_TAIL_PAGE_INDEX, 0U, 0U, 0U, total_words);
    return 0;
  }

  total_words = meta.total_words;
  if(total_words != SEG_WORDS)
  {
    NandWriteStatus = NAND_GENERIC_FAIL;
    CaptureFailure(FAIL_DUMP_TOTAL_PAGES, seg_idx, 0U, 0U,
                   (Uint16)SEG_WORDS, (Uint16)total_words, total_words);
    return 0;
  }

  is_b = (seg_idx & 1UL) ? 1U : 0U;
  packet_fill = 0U;
  packet_count = 0UL;
  verify_live_segment = 0U;
  verify_next_word = 0UL;
  calculated_data_crc = 0xFFFFU;
  stream_word = 0UL;
  memset(ADS1278_TxPacket, 0xFF, sizeof(ADS1278_TxPacket));

  if((g_next_seg_idx != 0UL) &&
     (seg_idx == (g_next_seg_idx - 1UL)) &&
     (total_words == SEG_WORDS))
  {
    verify_live_segment = 1U;
  }

  for(chunk_idx = 0U; chunk_idx < 2U; chunk_idx++)
  {
    if(chunk_idx == 0U)
    {
      page_in_pair = is_b ? 1U : 0U;
      chunk_offset = 0U;
      chunk_words = (Uint16)PAIR_FIRST_PAGE_WORDS;
    }
    else
    {
      page_in_pair = PAIR_TAIL_PAGE_INDEX;
      chunk_offset = is_b ? (Uint16)SEG_B_TAIL_OFFSET : (Uint16)SEG_A_TAIL_OFFSET;
      chunk_words = (Uint16)SEG_TAIL_WORDS;
    }

    if(Log_ReadPage(seg_idx, page_in_pair, NAND_PageBuf) == 0U)
    {
      CaptureFailure(FAIL_DUMP_READ_PAGE, seg_idx, page_in_pair, 0U, 0U, 0U, stream_word);
      return 0;
    }

    calculated_data_crc =
      CRC16_WordsUpdate(calculated_data_crc,
                        &NAND_PageBuf[chunk_offset],
                        (Uint32)chunk_words);

    for(i = 0U; i < chunk_words; i++)
    {
      ADS1278_TxPacket[packet_fill++] = NAND_PageBuf[chunk_offset + i];
      stream_word++;
      if(packet_fill >= UART_PACKET_WORDS)
      {
        if(verify_live_segment != 0U)
        {
          if((verify_next_word + UART_PACKET_WORDS) > ADS1278_CAPTURE_WORDS)
          {
            NandWriteStatus = NAND_GENERIC_FAIL;
            CaptureFailure(FAIL_DUMP_PACKET_MISMATCH, seg_idx, page_in_pair, 0U,
                           (Uint16)ADS1278_CAPTURE_WORDS,
                           (Uint16)(verify_next_word + UART_PACKET_WORDS),
                           verify_next_word);
            return 0;
          }

          if(VerifyTxPacketWords(ADS1278_TxPacket,
                                 &ADS1278_WrPage[verify_next_word],
                                 UART_PACKET_WORDS) == 0U)
          {
            CaptureFailure(FAIL_DUMP_PACKET_MISMATCH, seg_idx, page_in_pair, 0U,
                           0U, 0U, verify_next_word);
            return 0;
          }
          verify_next_word += UART_PACKET_WORDS;
        }

        samples_this_packet = (Uint16)(packet_fill / ADS1278_FRAME_WORDS);
        if((packet_count == 0UL) && (meta.tv_present != 0U))
        {
          SendSegmentTemVol(&meta);
        }
        SEND_DATA_PACKET(ADS1278_TxPacket,
                         samples_this_packet,
                         seg_idx,
                         meta.wave_id,
                         packet_count,
                         meta.packet_count,
                         total_words,
                         meta.points,
                         packet_count * (Uint32)UART_PACKET_POINTS,
                         meta.data_crc);
        packet_count++;
        packet_fill = 0U;
        memset(ADS1278_TxPacket, 0xFF, sizeof(ADS1278_TxPacket));
      }
    }
  }

  if((packet_fill != 0U) || ((packet_count == 0UL) && (total_words == 0UL)))
  {
    if(verify_live_segment != 0U)
    {
      if((verify_next_word + packet_fill) > ADS1278_CAPTURE_WORDS)
      {
        NandWriteStatus = NAND_GENERIC_FAIL;
        CaptureFailure(FAIL_DUMP_PACKET_MISMATCH, seg_idx, PAIR_TAIL_PAGE_INDEX, 0U,
                       (Uint16)ADS1278_CAPTURE_WORDS,
                       (Uint16)(verify_next_word + packet_fill),
                       verify_next_word);
        return 0;
      }

      if(VerifyTxPacketWords(ADS1278_TxPacket,
                             &ADS1278_WrPage[verify_next_word],
                             packet_fill) == 0U)
      {
        CaptureFailure(FAIL_DUMP_PACKET_MISMATCH, seg_idx, PAIR_TAIL_PAGE_INDEX, 0U,
                       0U, 0U, verify_next_word);
        return 0;
      }
      verify_next_word += packet_fill;
    }

    for(i = packet_fill; i < UART_PACKET_WORDS; i++)
    {
      ADS1278_TxPacket[i] = 0xFFFFU;
    }
    samples_this_packet = (Uint16)(packet_fill / ADS1278_FRAME_WORDS);
    SEND_DATA_PACKET(ADS1278_TxPacket,
                     samples_this_packet,
                     seg_idx,
                     meta.wave_id,
                     packet_count,
                     meta.packet_count,
                     total_words,
                     meta.points,
                     packet_count * (Uint32)UART_PACKET_POINTS,
                     meta.data_crc);
  }

  if((verify_live_segment != 0U) && (verify_next_word != total_words))
  {
    NandWriteStatus = NAND_GENERIC_FAIL;
    CaptureFailure(FAIL_DUMP_VERIFY_COUNT, seg_idx, PAIR_TAIL_PAGE_INDEX, 0U,
                   (Uint16)total_words, (Uint16)verify_next_word, verify_next_word);
    return 0;
  }

  if(calculated_data_crc != meta.data_crc)
  {
    NandWriteStatus = NAND_GENERIC_FAIL;
    CaptureFailure(FAIL_DUMP_DATA_CRC, seg_idx, PAIR_TAIL_PAGE_INDEX, 0U,
                   meta.data_crc, calculated_data_crc, total_words);
    return 0;
  }

  g_dump_seg_idx++;
  return 1;
}

void ServicePlaybackState(void)
{
  Uint16 send_result;
  Uint16 last_skip_fail;
  Uint32 before_seg_idx;
  Uint32 expected_segments;
  Uint32 played_segments;
  Uint32 skipped_segments;
  Uint32 last_skipped_seg;

  g_dump_seg_idx = 0UL;
  expected_segments = g_wave_count;
  played_segments = 0UL;
  skipped_segments = 0UL;
  last_skipped_seg = 0xFFFFFFFFUL;
  last_skip_fail = 0U;

  while((g_dump_seg_idx < g_next_seg_idx) &&
        (played_segments < expected_segments) &&
        (g_stop_request == 0U))
  {
    before_seg_idx = g_dump_seg_idx;
    send_result = (Uint16)Send_capture_from_Nand(0UL, 0U);
    if(send_result == 0U)
    {
#if RUNTIME_RECOVER_ENABLE
      skipped_segments++;
      last_skipped_seg = before_seg_idx;
      last_skip_fail = g_fail_code;
      SkipFailedDumpSegment();
#else
      g_app_state = APP_STATE_ERROR;
      AppSendStringRs485("ERR PLAY\r\n");
      return;
#endif
    }
    else if(g_dump_seg_idx > before_seg_idx)
    {
      played_segments++;
      /* 保持每段1000点完整；最后一包发送完且NAND数据CRC校验后，
       * 才进入命令接收窗口，最后一段同样保留此窗口。
       * PLAYING状态期间暂停前台温压任务。 */
      if(ServicePlaybackRxWindow(PLAYBACK_SEGMENT_RX_GAP_MS) != 0U)
      {
        break;
      }
    }
  }

  if(g_stop_request == 0U)
  {
    if(skipped_segments != 0UL)
    {
      AppSendStringRs485("WARN PLAY SKIPPED=0x");
      AppSendHex32(skipped_segments);
      AppSendStringRs485(" LAST=0x");
      AppSendHex32(last_skipped_seg);
      AppSendStringRs485(" FAIL=0x");
      AppSendHex32((Uint32)last_skip_fail);
      AppSendStringRs485("\r\n");
    }

    AppSendStringRs485("ACK PLAY DONE\r\n");
  }

  if(g_next_seg_idx >= Log_MaxSegments())
  {
    g_app_state = APP_STATE_FULL;
  }
  else
  {
    g_app_state = APP_STATE_IDLE;
  }
}
