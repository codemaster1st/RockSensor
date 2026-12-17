/* NAND应用管理：上电初始化/扫描、空闲清空和恢复信息。
 * 页读写、坏块处理及两段三页提交算法仍由nand_log.c负责。 */
#include "app_storage.h"
#include "app_config.h"
#include "app_state.h"
#include "app_capture.h"
#include "app_status.h"
#include "ads1278_capture.h"
#include "nand_log.h"
#include "rs485_wave.h"
#include "../bsp/board.h"
#include "../bsp/board_time.h"
#include "nand_MT29F_lld.h"

extern MT_uint8 driver_status;
extern volatile MT_uint8 g_nand_init_last_status;
extern struct parameter_page_t device_info;


static Uint16 ClearLogNand(void) 
{
  log_clear_result_t result;
  Uint16 fail_code;

  if(Log_ClearStorage(&result) != 0U)
  {
    if(result.new_bad_count != 0UL)
    {
      AppSendStringRs485("WARN NAND CLER NEWBAD=0x");
      AppSendHex32(result.new_bad_count);
      AppSendStringRs485(" LAST=0x");
      AppSendHex32(result.last_bad_block);
      AppSendStringRs485(" ACTION=SKIP MARKFAIL=0x");
      AppSendHex32(result.marker_persist_fail_count);
      AppSendStringRs485("\r\n");
    }
    return 1U;
  }

  if(result.fail_reason == LOG_CLEAR_FAIL_MARKER_READ)
  {
    fail_code = FAIL_CLER_BADMARK_READ;
  }
  else if(result.fail_reason == LOG_CLEAR_FAIL_ERASE)
  {
    fail_code = FAIL_CLER_ERASE;
  }
  else if(result.fail_reason == LOG_CLEAR_FAIL_RESET)
  {
    fail_code = FAIL_CLER_RESET;
  }
  else if(result.fail_reason == LOG_CLEAR_FAIL_RUNTIME_MAP)
  {
    fail_code = FAIL_CLER_RUNTIME_MAP;
  }
  else
  {
    fail_code = FAIL_CLER_UNCOVERED;
  }

  CaptureFailure(fail_code,
                 result.block,
                 result.page,
                 0U,
                 result.expected,
                 result.actual,
                 result.info);

  if(g_fail_code == 0U)
  {
    g_fail_code = fail_code;
  }

  return 0U;
}

void ServiceIdleCommands(void) 
{
  if(g_clear_request == 0U) 
  {
    return; 
  }

  g_clear_request = 0U; 
  g_stop_after_pair = 0U;
  StopSampling(); 
  ADS1278_OnOff(OFF); 
  g_ads1278_stream_started = 0U; 

  if(ClearLogNand() != 0U) 
  {
    g_app_state = APP_STATE_IDLE; 
    AppSendStringRs485("ACK CLER\r\n"); 
  }
  else 
  {
    if(g_fail_code == 0U) 
    {
      CaptureFailure(FAIL_CLER_NO_CODE, 
                     0UL, 
                     0U, 
                     0U, 
                     NAND_SUCCESS, 
                     NAND_SUCCESS, 
                     0UL); 
      if(g_fail_code == 0U) 
      {
        g_fail_code = FAIL_CLER_NO_CODE; 
      }
    }
    g_app_state = APP_STATE_ERROR; 
    AppSendStringRs485("ERR CLER\r\n"); 
  }
}

void AppReportSaveRecovery(void)
{
  log_save_recovery_t result;

  Log_GetLastSaveRecovery(&result);
  if(result.new_bad_count == 0UL)
  {
    return;
  }

  AppSendStringRs485("WARN NAND SAVE NEWBAD=0x");
  AppSendHex32(result.new_bad_count);
  AppSendStringRs485(" LAST=0x");
  AppSendHex32(result.last_bad_block);
  AppSendStringRs485(" ACTION=REMAP MARKFAIL=0x");
  AppSendHex32(result.marker_persist_fail_count);
  AppSendStringRs485("\r\n");
}

void AppReportScanRecovery(void)
{
  Uint32 hole_count;

  hole_count = Log_GetScanHolePairCount();
  if(hole_count == 0UL)
  {
    return;
  }

  AppSendStringRs485("WARN NAND SCAN HOLES=0x");
  AppSendHex32(hole_count);
  AppSendStringRs485(" LAST=0x");
  AppSendHex32(Log_GetScanLastHoleSegment());
  AppSendStringRs485("\r\n");
}

/* 保持原启动重试、几何检查及扫描顺序；此函数不启动声纹采集。 */
void AppStorage_Init(void)
{
  Uint16 nand_init_attempts;

  nand_init_attempts = 0U;
  while((driver_status != DRIVER_STATUS_INITIALIZED) &&
        (nand_init_attempts < NAND_BOOT_INIT_RETRY_LIMIT))
  {
    nand_init_attempts++;
    Init_Driver();
    if((driver_status != DRIVER_STATUS_INITIALIZED) &&
       (nand_init_attempts < NAND_BOOT_INIT_RETRY_LIMIT))
    {
      Delay_nMS(100U);
    }
  }

  if(driver_status != DRIVER_STATUS_INITIALIZED)
  {
    NandWriteStatus = g_nand_init_last_status;
    CaptureFailure(FAIL_BOOT_DRIVER_INIT, 0UL, 0U, 0U,
                   DRIVER_STATUS_INITIALIZED, driver_status,
                   (Uint32)g_nand_init_last_status);
    g_log_geometry_ok = 0U;
    ADS1278_OnOff(OFF);
    Led_SetWait(0U);
    g_app_state = APP_STATE_ERROR;
    AppSendStringRs485("READY_15H\r\n");
    AppSendStringRs485("ERR NAND INIT\r\n");
  }
  else
  {
    Log_RuntimeBadInit();

    g_log_geometry_ok = Log_CheckGeometry();
    if(g_log_geometry_ok == 0U)
    {
      CaptureFailure(FAIL_BOOT_GEOMETRY, 0UL, 0U, 0U,
                     (Uint16)NAND_PAGE_MAIN_BYTES,
                     (Uint16)device_info.data_bytes_per_page,
                     device_info.pages_per_block);
      ADS1278_OnOff(OFF);
      Led_SetWait(0U);
      g_app_state = APP_STATE_ERROR;
      AppSendStringRs485("ERR GEOM\r\n");
    }
    else
    {
      while(Scan_next_segment() == 0)
      {
#if RUNTIME_RECOVER_ENABLE
        Delay_nMS(100U);
#else
        error();
#endif
      }
      ADS1278_OnOff(OFF);
      Led_SetWait(0U);
      if(g_next_seg_idx >= Log_MaxSegments())
      {
        g_app_state = APP_STATE_FULL;
      }
      else
      {
        g_app_state = APP_STATE_IDLE;
      }
      AppSendStringRs485("READY_15H\r\n");
      AppReportScanRecovery();
    }
  }
}
