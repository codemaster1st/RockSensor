/* 一段采集的应用流程：启动 -> 1000点 -> NAND保存 -> 原间隔等待。
 * 保存后的整段校验接口当前为保留实现，具体边界见nand_log.h。
 * 底层DRDY轮询和SPI接收中断仍在ads1278_capture.c，不在此改变读取时序。 */
#include "app_capture.h"
#include "app_config.h"
#include "app_state.h"
#include "app_command.h"
#include "app_storage.h"
#include "app_telemetry.h"
#include "app_status.h"
#include "ads1278_capture.h"
#include "nand_log.h"
#include "tem_vol_detec.h"
#include "rs485_wave.h"
#include "../bsp/board.h"
#include "../bsp/board_time.h"

static Uint16 WaitForAds1278FrameSync(void);

#ifdef __TI_COMPILER_VERSION__ 
#if __TI_COMPILER_VERSION__ >= 15009000 
#pragma CODE_SECTION(WaitForAds1278FrameSync, ".TI.ramfunc") 
#else 
#pragma CODE_SECTION(WaitForAds1278FrameSync, "ramfuncs") 
#endif 
#endif

static Uint16 WaitForAds1278FrameSync(void) 
{
  Uint32 wait_start_ms;
  Uint32 poll_count;

  wait_start_ms = CpuTimer0.Count;
  poll_count = 0UL;

  while(BOARD_ADS1278_DRDY == 1) 
  {
    ServiceCommandRx();
    if(g_stop_request != 0U)
    {
      return ADS1278_CAPTURE_STATUS_STOPPED;
    }

    poll_count++;
    if(((Uint32)(CpuTimer0.Count - wait_start_ms) >=
        ADS1278_SYNC_TIMEOUT_MS) ||
       (poll_count >= ADS1278_WAIT_POLL_LIMIT))
    {
      return ADS1278_CAPTURE_STATUS_WAIT_LOW_TIMEOUT;
    }
  }

  wait_start_ms = CpuTimer0.Count;
  poll_count = 0UL;

  while(BOARD_ADS1278_DRDY == 0) 
  {
    ServiceCommandRx();
    if(g_stop_request != 0U)
    {
      return ADS1278_CAPTURE_STATUS_STOPPED;
    }

    poll_count++;
    if(((Uint32)(CpuTimer0.Count - wait_start_ms) >=
        ADS1278_SYNC_TIMEOUT_MS) ||
       (poll_count >= ADS1278_WAIT_POLL_LIMIT))
    {
      return ADS1278_CAPTURE_STATUS_WAIT_HIGH_TIMEOUT;
    }
  }

  return ADS1278_CAPTURE_STATUS_OK;
}

Uint16 EnsureAds1278StreamRunning(void) 
{
  Uint16 sync_status;

  if(g_ads1278_stream_started == 0U) 
  {
    ADS1278_OnOff(ON); 
  }

  sync_status = WaitForAds1278FrameSync();
  if(sync_status == ADS1278_CAPTURE_STATUS_OK)
  {
    g_ads1278_stream_started = 1U;
  }
  else
  {
    ADS1278_OnOff(OFF);
    g_ads1278_stream_started = 0U;
  }

  return sync_status;
}

static Uint32 AlignDownToFrameWords(Uint32 words) 
{
  return (words - (words % ADS1278_FRAME_WORDS)); 
}

void CompleteCaptureStop(void)
{
  g_stop_after_pair = 0U;
  g_stop_request = 0U;
  g_app_state = APP_STATE_IDLE;
  AppSendStringRs485("ACK STOP DONE\r\n");
}

static Uint16 WaitAfterSegmentSave(Uint32 wait_start_ms, Uint32 wait_ms)
{
  while(((Uint32)(CpuTimer0.Count - wait_start_ms) < wait_ms) &&
        (g_stop_request == 0U) &&
        (g_stop_after_pair == 0U)) 
  {
    ServiceCommandRx(); 
    ServiceDeferredStopFeedback();
    ServiceTemVol(1U, wait_start_ms, wait_ms);
    if((g_stop_request == 0U) && (g_stop_after_pair == 0U) &&
       ((Uint32)(CpuTimer0.Count - wait_start_ms) < wait_ms))
      Delay_nMS(1U); 
  }

  return ((g_stop_request == 0U) && (g_stop_after_pair == 0U)); 
}

void ServiceCaptureState(void) 
{
  Uint32 actual_words; 
  Uint32 saved_seg_idx; 
  Uint16 capture_status;

  if(g_next_seg_idx >= Log_MaxSegments()) 
  {
    StopSampling(); 
    ADS1278_OnOff(OFF); 
    g_app_state = APP_STATE_FULL; 
    AppSendStringRs485("ERR FULL\r\n"); 
    return; 
  }

  CaptureBusy_Set(1U); 
  actual_words = AcquireSegmentUntilFullOrStop(); 
  ServiceDeferredStopFeedback();
  capture_status = ADS1278_GetLastCaptureStatus();
  actual_words = AlignDownToFrameWords(actual_words); 

  if(capture_status == ADS1278_CAPTURE_STATUS_STOPPED)
  {
    CaptureBusy_Set(0U);
    CompleteCaptureStop();
    return;
  }

  if(capture_status != ADS1278_CAPTURE_STATUS_OK)
  {
    StopSampling();
    ADS1278_OnOff(OFF);
    g_ads1278_stream_started = 0U;
    CaptureFailure(FAIL_ADS1278_DRDY_TIMEOUT,
                   g_next_seg_idx,
                   0U,
                   0U,
                   ADS1278_CAPTURE_STATUS_OK,
                   capture_status,
                   actual_words);
    g_stop_after_pair = 0U;
    CaptureBusy_Set(0U);
    g_app_state = APP_STATE_ERROR;
    AppSendStringRs485("ERR ADS DRDY\r\n");
    return;
  }

  if(actual_words >= SEG_WORDS)
  {
    segment_tv_t tv = {0};
    const TemVolSample *sample;

    actual_words = SEG_WORDS;
    saved_seg_idx = g_next_seg_idx;
    /* 采样已经停止；读取失败时只保留本次尝试的时间。 */
    tv.sampled_ms = CpuTimer0.Count;
    if(TemVol_Read() != 0U)
    {
      sample = TemVol_GetSample();
      tv.battery_mv = sample->battery_mv;
      tv.temperature_raw = sample->temperature_raw;
      tv.flags = SEG_TV_VALID_FLAG;
      tv.sampled_ms = sample->updated_ms;
    }

    FlagWrRdOK = Save_capture_to_Nand((const Uint16 *)ADS1278_WrPage,
                                     actual_words,
                                     g_capture_wait_ms,
                                     &tv);
    AppReportSaveRecovery();
    if(FlagWrRdOK == 0) 
    {
      g_stop_after_pair = 0U;
      if(g_fail_code == FAIL_SAVE_CAPACITY) 
      {
        g_app_state = APP_STATE_FULL; 
        AppSendStringRs485("ERR FULL\r\n"); 
      }
      else 
      {
#if RUNTIME_RECOVER_ENABLE 
        SkipFailedWriteSegment(); 
#endif 
        g_app_state = APP_STATE_ERROR; 
        AppSendStringRs485("ERR SAVE\r\n"); 
      }
      CaptureBusy_Set(0U); 
      return; 
    }

    FlagWrRdOK = VerifySegmentData(saved_seg_idx, (const Uint16 *)ADS1278_WrPage, actual_words); 
    if(FlagWrRdOK == 0) 
    {
      g_stop_after_pair = 0U;
      g_app_state = APP_STATE_ERROR; 
      AppSendStringRs485("ERR VERIFY\r\n"); 
      CaptureBusy_Set(0U); 
      return; 
    }
  }

  CaptureBusy_Set(0U); 

  if(g_next_seg_idx >= Log_MaxSegments()) 
  {
    g_stop_after_pair = 0U;
    StopSampling(); 
    ADS1278_OnOff(OFF); 
    g_app_state = APP_STATE_FULL; 
    AppSendStringRs485("ERR FULL\r\n"); 
  }
  else if((g_stop_after_pair != 0U) &&
          (g_pair_pending == 0U))
  {
    CompleteCaptureStop();
  }
  else if(g_stop_request != 0U) 
  {
    CompleteCaptureStop();
  }
  else 
  {
    g_wait_start_ms = CpuTimer0.Count;
    WaitAfterSegmentSave(g_wait_start_ms, g_capture_wait_ms);
    if(g_stop_request != 0U) 
    {
      CompleteCaptureStop();
    }
  }
}
