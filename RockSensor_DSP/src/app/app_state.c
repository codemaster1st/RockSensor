/* 应用共享状态集中定义；保持既有符号名，方便CCS Watch和中断访问。
 * g_pair_*表示两段波形拼成三页NAND记录，与双板同步无关。
 * 缓冲区仍使用原ADCDATA段，不能在其他模块再次定义。 */
#include "app_state.h"
#include "app_config.h"
#include "ads1278_capture.h"
#include "nand_log.h"

#pragma DATA_SECTION(ADS1278_WrPage,"ADCDATA");
volatile Uint16 ADS1278_WrPage[ADS1278_CAPTURE_WORDS];
Uint16 ADS1278_TxPacket[UART_PACKET_WORDS];
volatile int FlagDatRdy;
volatile int FlagSampling;
volatile int FlagWrRdOK;
volatile Uint32 Offset;
volatile Uint16 NandWritePages;
volatile Uint16 NandWriteStatus;
volatile Uint32 g_next_seg_idx;
volatile Uint32 g_dump_seg_idx;
volatile Uint32 g_wait_start_ms;
volatile Uint16 g_fail_code;
volatile Uint16 g_fail_nand_status;
volatile Uint16 g_fail_page;
volatile Uint16 g_fail_word;
volatile Uint16 g_fail_expected;
volatile Uint16 g_fail_actual;
volatile Uint32 g_fail_seg_idx;
volatile Uint32 g_fail_info;
volatile Uint32 g_fail_count;
Uint16 g_ads1278_stream_started;
Uint16 g_drdy_low_latched;
volatile Uint16 g_first_frame_pending;
volatile app_state_t g_app_state;
volatile Uint16 g_stop_request;
volatile Uint16 g_stop_after_pair;
volatile Uint16 g_clear_request;
volatile Uint32 g_wave_count;
volatile Uint32 g_next_wave_id;
volatile Uint16 g_log_geometry_ok;
volatile Uint16 g_pair_pending;
volatile Uint32 g_pair_seg_a_idx;
volatile Uint32 g_pair_seg_a_wave_id;
volatile Uint16 g_pair_seg_a_data_crc;
volatile Uint32 g_capture_wait_ms;

#pragma DATA_SECTION(NAND_PageBuf,"ADCDATA");
Uint16 NAND_PageBuf[NAND_PAGE_BUFFER_WORDS];
#if NAND_STRICT_VERIFY_ENABLE
#pragma DATA_SECTION(NAND_VerifyPageBuf,"ADCDATA");
Uint16 NAND_VerifyPageBuf[NAND_PAGE_BUFFER_WORDS];
#endif

#pragma DATA_SECTION(g_pair_tail_a,"ADCDATA");
volatile Uint16 g_pair_tail_a[SEG_TAIL_WORDS + SEG_COMMIT_RECORD_WORDS];


void AppState_Reset(void)
{
  FlagDatRdy = 0;
  FlagWrRdOK = 0;
  FlagSampling = 0;
  NandWritePages = 0;
  NandWriteStatus = NAND_SUCCESS;
  Offset = 0U;
  g_next_seg_idx = 0UL;
  g_dump_seg_idx = 0UL;
  g_wait_start_ms = 0UL;
  g_fail_code = FAIL_NONE;
  g_fail_nand_status = NAND_SUCCESS;
  g_fail_page = 0U;
  g_fail_word = 0U;
  g_fail_expected = 0U;
  g_fail_actual = 0U;
  g_fail_seg_idx = 0UL;
  g_fail_info = 0UL;
  g_fail_count = 0UL;
  g_ads1278_stream_started = 0U;
  g_drdy_low_latched = 0U;
  g_first_frame_pending = 0U;
  g_app_state = APP_STATE_IDLE;
  g_stop_request = 0U;
  g_stop_after_pair = 0U;
  g_clear_request = 0U;
  g_wave_count = 0UL;
  g_next_wave_id = 1UL;
  g_log_geometry_ok = 0U;
  g_pair_pending = 0U;
  g_pair_seg_a_idx = 0UL;
  g_pair_seg_a_wave_id = 0UL;
  g_pair_seg_a_data_crc = 0U;
  g_capture_wait_ms = CAPTURE_WAIT_DEFAULT_MS;
}

void CaptureFailure(Uint16 code, Uint32 seg_idx, Uint16 page, Uint16 word, 
                    Uint16 expected, Uint16 actual, Uint32 info) 
{
  g_fail_code = code; 
  g_fail_seg_idx = seg_idx; 
  g_fail_page = page; 
  g_fail_word = word; 
  g_fail_expected = expected; 
  g_fail_actual = actual; 
  g_fail_info = info; 
  g_fail_nand_status = NandWriteStatus; 
  g_fail_count++; 
}
