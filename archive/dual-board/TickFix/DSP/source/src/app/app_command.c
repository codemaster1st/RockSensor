/* 命令接收和业务请求。只在前台调用，禁止在SPI接收中断内解析或回复。 */
#include "app_command.h"
#include "app_config.h"
#include "app_state.h"
#include "app_status.h"
#include "nand_log.h"
#include "rs485_wave.h"
#include "dual.h"

/* 4字符旧命令窗口及CAPT的8位十六进制参数，不增加协议握手。 */
static char g_cmd_window[4];
static Uint16 g_cmd_len;
static Uint16 g_capt_parameter_active;
static Uint16 g_capt_parameter_len;
static Uint32 g_capt_parameter_value;
static Uint32 g_capt_parameter_start_ms;
/* STOP在采样中仅登记请求；反馈延后，避免串口阻塞DRDY轮询。 */
static Uint16 g_stop_feedback_pending;

void AppCommand_Reset(void)
{
  Uint16 i;
  for(i = 0U; i < 4U; i++) g_cmd_window[i] = '\0';
  g_cmd_len = 0U;
  g_capt_parameter_active = 0U;
  g_capt_parameter_len = 0U;
  g_capt_parameter_value = 0UL;
  g_capt_parameter_start_ms = 0UL;
  g_stop_feedback_pending = 0U;
}


static void HandleCaptureStart(Uint32 wait_ms, Uint16 parameterized)
{
  if(wait_ms < CAPTURE_WAIT_MIN_MS)
  {
    AppSendStringRs485("ERR CAPT RANGE\r\n");
    return;
  }

  if(g_clear_request) { AppSendStringRs485("ERR BUSY\r\n"); return; }
  if(g_log_geometry_ok == 0U) 
  {
    AppSendStringRs485("ERR GEOM\r\n"); 
    return; 
  }

  if(g_app_state == APP_STATE_IDLE) 
  {
    if(g_next_seg_idx >= Log_MaxSegments()) 
    {
      g_app_state = APP_STATE_FULL; 
      AppSendStringRs485("ERR FULL\r\n"); 
    }
    else 
    {
      g_capture_wait_ms = wait_ms;
      g_stop_request = 0U; 
      g_stop_after_pair = 0U;
      g_app_state = APP_STATE_CAPTURING; 
      if(parameterized != 0U)
      {
        AppSendStringRs485("ACK CAPT POINTS=0x");
        AppSendHex32(SEG_POINTS);
        AppSendStringRs485(" WAIT_MS=0x");
        AppSendHex32(g_capture_wait_ms);
        AppSendStringRs485("\r\n");
      }
      else
      {
        AppSendStringRs485("ACK CAPS\r\n");
      }
    }
  }
  else if(g_app_state == APP_STATE_FULL) 
  {
    AppSendStringRs485("ERR FULL\r\n"); 
  }
  else 
  {
    AppSendStringRs485("ERR BUSY\r\n"); 
  }
}

static void HandleCommandCaps(void)
{
  HandleCaptureStart(CAPTURE_WAIT_DEFAULT_MS, 0U);
}

static void HandleCommandCapt(Uint32 wait_ms)
{
  HandleCaptureStart(wait_ms, 1U);
}

static void HandleCommandStop(void) 
{
  Uint16 stop_deferred;

  stop_deferred = 0U;

  if(g_app_state == APP_STATE_CAPTURING)
  {
    if((g_pair_pending != 0U) || g_dual_phase==2U || g_dual_phase==3U)
    {
      g_stop_after_pair = 1U;
      stop_deferred = 1U;
    }
    else
    {
      g_stop_request = 1U;
    }
  }
  else if(g_app_state == APP_STATE_PLAYING)
  {
    g_stop_request = 1U;
  }

  if(g_app_state == APP_STATE_CAPTURING)
  {
    /* 立即登记STOP请求，退出当前活动SPI采样段后再应答。 */
    g_stop_feedback_pending = (stop_deferred != 0U) ? 3U : 1U;
    return;
  }

  AppSendStringRs485("ACK STOP\r\n");

  /* 重发STOP可补取丢失的完成应答，无需发送STAT。 */
  if(g_app_state == APP_STATE_IDLE)
    AppSendStringRs485("ACK STOP DONE\r\n");

  if(stop_deferred != 0U)
  {
    AppSendStringRs485("WARN CAP STOP DEFERRED\r\n");
  }
}

/* 活动采样结束后才发送STOP反馈；成对NAND提交规则仍由采集层处理。 */

void ServiceDeferredStopFeedback(void)
{
  Uint16 pending;
  if((FlagSampling != 0) || (g_stop_feedback_pending == 0U)) return;
  pending = g_stop_feedback_pending;
  g_stop_feedback_pending = 0U;
  AppSendCommandFeedback(1U);
  AppSendStringRs485("ACK STOP\r\n");
  if((pending & 2U) != 0U)
    AppSendStringRs485("WARN CAP STOP DEFERRED\r\n");
}

static void HandleCommandPlaybackStop(void) 
{
  if(g_app_state == APP_STATE_PLAYING) 
  {
    g_stop_request = 1U; 
    AppSendStringRs485("ACK PSTP\r\n"); 
  }
  else 
  {
    AppSendStringRs485("ERR BAD_STATE\r\n"); 
  }
}

static void HandleCommandPlay(void) 
{
  if(g_clear_request || g_app_state==APP_STATE_ERROR) { AppSendStringRs485("ERR BUSY\r\n"); return; }
  if(g_log_geometry_ok == 0U) 
  {
    AppSendStringRs485("ERR GEOM\r\n"); 
    return; 
  }

  if(g_app_state == APP_STATE_CAPTURING) 
  {
    AppSendStringRs485("ERR BUSY\r\n"); 
    return; 
  }

  if(g_app_state == APP_STATE_PLAYING) 
  {
    AppSendStringRs485("ERR BUSY\r\n"); 
    return; 
  }

  if((g_wave_count == 0UL) || (g_next_seg_idx == 0UL)) 
  {
    AppSendStringRs485("ERR EMPTY\r\n"); 
    return; 
  }

  g_stop_request = 0U; 
  g_dump_seg_idx = 0UL; 
  g_app_state = APP_STATE_PLAYING; 
  AppSendStringRs485("ACK PLAY\r\n"); 
}

static void HandleCommandNandHealth(void)
{
  log_health_stats_t stats;

  if(g_log_geometry_ok == 0U)
  {
    AppSendStringRs485("ERR GEOM\r\n");
    return;
  }

  if((g_app_state == APP_STATE_CAPTURING) ||
     (g_app_state == APP_STATE_PLAYING))
  {
    AppSendStringRs485("ERR BUSY\r\n");
    return;
  }

  if(Log_GetHealthStats(&stats) == 0U)
  {
    AppSendStringRs485("ERR NAND\r\n");
    return;
  }

  AppSendStringRs485("NAND TOTAL=0x");
  AppSendHex32(stats.total_blocks);
  AppSendStringRs485(" GOOD=0x");
  AppSendHex32(stats.good_blocks);
  AppSendStringRs485(" BAD=0x");
  AppSendHex32(stats.bad_blocks);
  AppSendStringRs485(" OOBBAD=0x");
  AppSendHex32(stats.oob_bad_blocks);
  AppSendStringRs485(" RBAD=0x");
  AppSendHex32(stats.runtime_bad_blocks);
  AppSendStringRs485(" UNKNOWN=0x");
  AppSendHex32(stats.unknown_blocks);
  AppSendStringRs485(" READFAIL=0x");
  AppSendHex32(stats.marker_read_fail_count);
  AppSendStringRs485(" HEALTH_BP=0x");
  AppSendHex32(stats.health_basis_points);
  AppSendStringRs485(" LASTFAIL=0x");
  AppSendHex32(stats.last_marker_read_fail_block);
  AppSendStringRs485("\r\n");
}

static Uint16 CommandWindowEquals(const char *cmd) 
{
  Uint16 i; 

  if(g_cmd_len < 4U) 
  {
    return 0U; 
  }

  for(i = 0U; i < 4U; i++) 
  {
    if(g_cmd_window[i] != cmd[i]) 
    {
      return 0U; 
    }
  }

  return 1U; 
}

static void ResetScibReceiver(void) 
{
  ScibRegs.SCICTL1.bit.SWRESET = 0; 
  ScibRegs.SCIFFRX.bit.RXFIFORESET = 0; 
  ScibRegs.SCIFFRX.bit.RXFFOVRCLR = 1; 
  ScibRegs.SCIFFRX.bit.RXFFINTCLR = 1; 
  ScibRegs.SCIFFRX.bit.RXFIFORESET = 1; 
  ScibRegs.SCICTL1.bit.SWRESET = 1; 
}

static void ResetCaptParameterReceiver(void)
{
  g_capt_parameter_active = 0U;
  g_capt_parameter_len = 0U;
  g_capt_parameter_value = 0UL;
}

static Uint16 HexDigitValue(char ch, Uint16 *value)
{
  if((ch >= '0') && (ch <= '9'))
  {
    *value = (Uint16)(ch - '0');
    return 1U;
  }
  if((ch >= 'A') && (ch <= 'F'))
  {
    *value = (Uint16)(ch - 'A' + 10);
    return 1U;
  }
  if((ch >= 'a') && (ch <= 'f'))
  {
    *value = (Uint16)(ch - 'a' + 10);
    return 1U;
  }
  return 0U;
}

static void ServiceCaptParameterTimeout(void)
{
  if((g_capt_parameter_active != 0U) &&
     ((Uint32)(CpuTimer0.Count - g_capt_parameter_start_ms) >=
      CAPT_PARAMETER_TIMEOUT_MS))
  {
    ResetCaptParameterReceiver();
    AppSendStringRs485("ERR CAPT FORMAT\r\n");
  }
}

/* 采集期仅接受STOP；回放期仅接受PSTP/STOP，保护原有时序窗口。 */

static void PushCommandByte(char ch) 
{
  Uint16 digit;

  if(g_capt_parameter_active != 0U)
  {
    if(HexDigitValue(ch, &digit) == 0U)
    {
      ResetCaptParameterReceiver();
      AppSendStringRs485("ERR CAPT FORMAT\r\n");
    }
    else
    {
      g_capt_parameter_value =
        (g_capt_parameter_value << 4) | (Uint32)digit;
      g_capt_parameter_len++;
      if(g_capt_parameter_len >= CAPT_PARAMETER_DIGITS)
      {
        Uint32 wait_ms;

        wait_ms = g_capt_parameter_value;
        ResetCaptParameterReceiver();
        HandleCommandCapt(wait_ms);
      }
      return;
    }
  }

  if(g_cmd_len < 4U) 
  {
    g_cmd_window[g_cmd_len] = ch; 
    g_cmd_len++; 
  }
  else 
  {
    g_cmd_window[0] = g_cmd_window[1]; 
    g_cmd_window[1] = g_cmd_window[2]; 
    g_cmd_window[2] = g_cmd_window[3]; 
    g_cmd_window[3] = ch; 
  }

  /* 整个采集会话仅接受STOP。禁止发送STAT回显或正文、忙状态应答，
   * 以及维护命令应答，避免阻塞DRDY轮询。 */
  if(g_app_state == APP_STATE_CAPTURING)
  {
    if(CommandWindowEquals("STOP") != 0U)
    {
      g_cmd_len = 0U;
      HandleCommandStop();
    }
    return;
  }

  /* 回放仅在完整段之间接收命令。该短窗口保留给停止请求；
   * 状态与维护应答不得延长窗口，
   * 也不得穿插到下一段波形数据中。 */
  if(g_app_state == APP_STATE_PLAYING)
  {
    if(CommandWindowEquals("PSTP") != 0U)
    {
      g_cmd_len = 0U;
      AppSendCommandFeedback(5U);
      HandleCommandPlaybackStop();
    }
    else if(CommandWindowEquals("STOP") != 0U)
    {
      g_cmd_len = 0U;
      AppSendCommandFeedback(1U);
      HandleCommandStop();
    }
    return;
  }

  if(CommandWindowEquals("CAPT") != 0U)
  {
    g_cmd_len = 0U;
    g_capt_parameter_active = 1U;
    g_capt_parameter_len = 0U;
    g_capt_parameter_value = 0UL;
    g_capt_parameter_start_ms = CpuTimer0.Count;
  }
  else if(CommandWindowEquals("CAPS") != 0U) 
  {
    AppSendCommandFeedback(0U); 
    HandleCommandCaps(); 
  }
  else if(CommandWindowEquals("STOP") != 0U) 
  {
    AppSendCommandFeedback(1U); 
    HandleCommandStop(); 
  }
  else if(CommandWindowEquals("DPLY") || CommandWindowEquals("DLST"))
  {
    Uint16 latest=CommandWindowEquals("DLST");
    g_cmd_len=0;
    if(!g_log_geometry_ok || g_clear_request || g_app_state==APP_STATE_ERROR)
      AppSendStringRs485("ERR DUAL STATE\r\n");
    else if(!g_wave_count) AppSendStringRs485("ERR EMPTY\r\n");
    else {
      g_stop_request=0;
      g_dual_play=latest ? 2U : 1U;
      g_app_state=APP_STATE_PLAYING;
      AppSendStringRs485("ACK DPLY\r\n");
    }
  }
  else if(CommandWindowEquals("PLAY") != 0U)
  {
    AppSendCommandFeedback(2U); 
    HandleCommandPlay(); 
  }
  else if(CommandWindowEquals("PSTP") != 0U) 
  {
    AppSendCommandFeedback(5U); 
    HandleCommandPlaybackStop(); 
  }
  else if(CommandWindowEquals("CLER") != 0U) 
  {
    g_cmd_len=0U;
    AppSendStringRs485("ERR DUAL CLEAR DISABLED\r\n");
  }
  else if(CommandWindowEquals("STAT") != 0U) 
  {
    AppSendCommandFeedback(4U); 
    AppSendStatus(); 
#ifdef ROCK_V3
    DualStatus();
#endif
  }
  else if(CommandWindowEquals("NAND") != 0U)
  {
    HandleCommandNandHealth();
  }
}

/* 每次最多处理32字节，保持原轮询预算；采样、等待和回放均复用本入口。 */

void ServiceCommandRx(void) 
{
  Uint16 rx; 
  Uint16 guard; 

  ServiceCaptParameterTimeout();

  if((ScibRegs.SCIRXST.bit.RXERROR != 0U) || 
     (ScibRegs.SCIFFRX.bit.RXFFOVF != 0U)) 
  {
    ResetScibReceiver(); 
  }

  for(guard = 0U; guard < 32U; guard++) 
  {
    if((ScibRegs.SCIFFRX.bit.RXFFST == 0U) && 
       (ScibRegs.SCIRXST.bit.RXRDY == 0U)) 
    {
      break; 
    }

    rx = ScibRegs.SCIRXBUF.all & 0x00FFU; 
    PushCommandByte((char)rx); 

    if((ScibRegs.SCIRXST.bit.RXERROR != 0U) || 
       (ScibRegs.SCIFFRX.bit.RXFFOVF != 0U)) 
    {
      ResetScibReceiver(); 
      break; 
    }
  }

  ScibRegs.SCIFFRX.bit.RXFFINTCLR = 1; 
  ServiceCaptParameterTimeout();
}
