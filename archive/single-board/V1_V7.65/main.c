
#include "DSP28x_Project.h" 
#include "f2833x_pinmux.h" 
#include "nand_MT29F_lld.h" 
#include "src/app/rs485_wave.h" 
#include "src/app/ads1278_capture.h" 
#include "src/app/nand_log.h" 
#include "src/app/playback.h" 
#include <stdio.h> 

static void Led_SetWait(Uint16 led_on); 
static Uint16 WaitForAds1278FrameSync(void); 
static Uint16 ClearLogNand(void); 
static void AppReportSaveRecovery(void); 
static void AppReportScanRecovery(void);

#ifdef __TI_COMPILER_VERSION__ 
#if __TI_COMPILER_VERSION__ >= 15009000 
#pragma CODE_SECTION(WaitForAds1278FrameSync, ".TI.ramfunc") 
#else 
#pragma CODE_SECTION(WaitForAds1278FrameSync, "ramfuncs") 
#endif 
#endif 

#define SCIB_TEXT_OUTPUT_ENABLE    0U 
#define RUNTIME_RECOVER_ENABLE     1U 
#define NAND_BOOT_INIT_RETRY_LIMIT  3U

#define FAIL_NONE                  0U 
#define FAIL_VERIFY_TOTAL_WORDS    6U 
#define FAIL_VERIFY_READ_PAGE      7U 
#define FAIL_VERIFY_DATA_MISMATCH  8U 
#define FAIL_BOOT_DRIVER_INIT      14U 
#define FAIL_BOOT_GEOMETRY         17U 
#define FAIL_CLER_GEOM             19U 
#define FAIL_CLER_RANGE            20U 
#define FAIL_CLER_ADDR             21U 
#define FAIL_CLER_ERASE            22U 
#define FAIL_CLER_NO_CODE          23U 
#define FAIL_CLER_UNCOVERED        24U 
#define FAIL_CLER_BADMARK_READ     49U 
#define FAIL_CLER_BADMARK_UNCOVERED 50U 
#define FAIL_CLER_RESET            51U
#define FAIL_CLER_RUNTIME_MAP      52U
#define FAIL_ADS1278_DRDY_TIMEOUT  53U

extern void scib_echoback_init(void); 
extern void InitCpuTimers(void); 
extern void ConfigCpuTimer(struct CPUTIMER_VARS *, float, float); 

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
static Uint16 g_ads1278_stream_started; 
Uint16 g_drdy_low_latched; 
volatile Uint16 g_first_frame_pending; 
volatile app_state_t g_app_state; 
volatile Uint16 g_stop_request; 
static volatile Uint16 g_stop_after_pair;
static volatile Uint16 g_clear_request; 
volatile Uint32 g_wave_count; 
volatile Uint32 g_next_wave_id; 
static volatile Uint16 g_log_geometry_ok; 
volatile Uint16 g_pair_pending; 
volatile Uint32 g_pair_seg_a_idx; 
volatile Uint32 g_pair_seg_a_wave_id; 
volatile Uint16 g_pair_seg_a_data_crc; 
static char g_cmd_window[4]; 
static Uint16 g_cmd_len; 

#pragma DATA_SECTION(NAND_PageBuf,"ADCDATA"); 
Uint16 NAND_PageBuf[NAND_PAGE_BUFFER_WORDS]; 
#if NAND_STRICT_VERIFY_ENABLE 
#pragma DATA_SECTION(NAND_VerifyPageBuf,"ADCDATA"); 
Uint16 NAND_VerifyPageBuf[NAND_PAGE_BUFFER_WORDS]; 
#endif 

#pragma DATA_SECTION(g_pair_tail_a,"ADCDATA"); 
volatile Uint16 g_pair_tail_a[SEG_TAIL_WORDS + SEG_COMMIT_RECORD_WORDS]; 

extern Uint16 RamfuncsLoadStart; 
extern Uint16 RamfuncsLoadEnd; 
extern Uint16 RamfuncsRunStart; 
extern MT_uint8 driver_status; 
extern volatile MT_uint8 g_nand_init_last_status;
extern struct parameter_page_t device_info; 

void Delay_nMS(unsigned int n) 
{
  Uint32 temp; 
  temp  = CpuTimer0.Count; 
  while((Uint32)(CpuTimer0.Count - temp) < (Uint32)n); 
}

void error(void) 
{
#if RUNTIME_RECOVER_ENABLE 
  Led_SetWait(1U); 
  return; 
#else 
  __asm("     ESTOP0"); 
  for (;;) 
    ; 
#endif 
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

__interrupt void cpu_timer0_isr(void) 
{
  CpuTimer0.Count++; 
  PieCtrlRegs.PIEACK.all = PIEACK_GROUP1; 
}

void init_zone6_zone7(void) 
{

    EALLOW; 
    SysCtrlRegs.PCLKCR3.bit.XINTFENCLK = 1; 
    EDIS; 

    InitXintf16Gpio(); 
    EALLOW; 

    XintfRegs.XINTCNF2.bit.XTIMCLK = 1; 

    XintfRegs.XINTCNF2.bit.WRBUFF = 3; 

    XintfRegs.XINTCNF2.bit.CLKOFF = 0; 

    XintfRegs.XINTCNF2.bit.CLKMODE = 1; 

    XintfRegs.XINTCNF2.bit.HOLD = 0; 

    XintfRegs.XTIMING6.bit.XWRLEAD   = 1; 
    XintfRegs.XTIMING6.bit.XWRACTIVE = 3; 
    XintfRegs.XTIMING6.bit.XWRTRAIL  = 1; 

    XintfRegs.XTIMING6.bit.XRDLEAD   = 1; 
    XintfRegs.XTIMING6.bit.XRDACTIVE = 3; 
    XintfRegs.XTIMING6.bit.XRDTRAIL  = 1; 

    XintfRegs.XTIMING6.bit.X2TIMING = 0; 

    XintfRegs.XTIMING6.bit.USEREADY  = 0; 
    XintfRegs.XTIMING6.bit.READYMODE = 0; 

    XintfRegs.XTIMING6.bit.XSIZE = 3; 

    XintfRegs.XTIMING7.bit.XWRLEAD   = 1; 
    XintfRegs.XTIMING7.bit.XWRACTIVE = 3; 
    XintfRegs.XTIMING7.bit.XWRTRAIL  = 1; 

    XintfRegs.XTIMING7.bit.XRDLEAD   = 1; 
    XintfRegs.XTIMING7.bit.XRDACTIVE = 3; 
    XintfRegs.XTIMING7.bit.XRDTRAIL  = 1; 

    XintfRegs.XTIMING7.bit.X2TIMING = 0; 

    XintfRegs.XTIMING7.bit.USEREADY = 0; 
    XintfRegs.XTIMING7.bit.READYMODE = 0; 

    XintfRegs.XTIMING7.bit.XSIZE = 3; 

    EDIS; 

   __asm(" RPT #7 || NOP"); 
}

static void Led_SetWait(Uint16 led_on) 
{
  if(led_on != 0U) 
  {
    GpioDataRegs.GPASET.bit.GPIO11 = 1; 
  }
  else 
  {
    GpioDataRegs.GPACLEAR.bit.GPIO11 = 1; 
  }
}

static void CaptureBusy_Set(Uint16 busy) 
{
  if(busy != 0U) 
  {
    GpioDataRegs.GPASET.bit.GPIO10 = 1; 
  }
  else 
  {
    GpioDataRegs.GPACLEAR.bit.GPIO10 = 1; 
  }
}

static const char *AppStateName(void) 
{
  switch(g_app_state) 
  {
  case APP_STATE_IDLE: 
    return "IDLE"; 
  case APP_STATE_CAPTURING: 
    return "CAPTURING"; 
  case APP_STATE_PLAYING: 
    return "PLAYING"; 
  case APP_STATE_FULL: 
    return "FULL"; 
  case APP_STATE_ERROR: 
    return "ERROR"; 
  default: 
    return "UNKNOWN"; 
  }
}

/*
 * AppSendStatus() intentionally stays in main.c for now.
 *
 * It is the STAT command response boundary and depends on app_state_t,
 * AppStateName(), NAND log capacity/address mapping, current counters,
 * and fail-code state. Moving it to rs485_wave would make the low-level
 * RS485 module depend on upper-layer application state. A future app_status
 * module should first introduce read-only state getters or an app_context
 * snapshot before moving this function.
 */
static void AppSendStatus(void) 
{
  Uint32 max_segments; 
  nand_addr_t addr; 

  max_segments = Log_MaxSegments(); 
  AppSendStringRs485("STAT S="); 
  AppSendStringRs485(AppStateName()); 
  AppSendStringRs485(" WAVES=0x"); 
  AppSendHex32(g_wave_count); 
  AppSendStringRs485(" NEXT=0x"); 
  AppSendHex32(g_next_seg_idx); 
  AppSendStringRs485(" MAX=0x"); 
  AppSendHex32(max_segments); 
  AppSendStringRs485(" GEOM=0x"); 
  AppSendHex32((Uint32)g_log_geometry_ok); 
  if((g_next_seg_idx < max_segments) && 
     (Log_GetSegAddr(g_next_seg_idx, 0U, &addr) != 0U)) 
  {
    AppSendStringRs485(" LUN=0x"); 
    AppSendHex32(addr.lun); 
    AppSendStringRs485(" BLOCK=0x"); 
    AppSendHex32(addr.block); 
    AppSendStringRs485(" PAGE=0x"); 
    AppSendHex32(addr.page); 
  }
  else 
  {
    AppSendStringRs485(" LUN=0xFFFFFFFF BLOCK=0xFFFFFFFF PAGE=0xFFFFFFFF"); 
  }
  AppSendStringRs485(" FAIL=0x"); 
  AppSendHex32((Uint32)g_fail_code); 
  AppSendStringRs485("\r\n"); 
}

static void HandleCommandCaps(void) 
{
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
      g_stop_request = 0U; 
      g_stop_after_pair = 0U;
      g_app_state = APP_STATE_CAPTURING; 
      AppSendStringRs485("ACK CAPS\r\n"); 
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

static void HandleCommandStop(void) 
{
  Uint16 stop_deferred;

  stop_deferred = 0U;

  if(g_app_state == APP_STATE_CAPTURING)
  {
    if((g_pair_pending != 0U) &&
       ((g_next_seg_idx & 1UL) != 0UL))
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

  AppSendStringRs485("ACK STOP\r\n");

  if(stop_deferred != 0U)
  {
    AppSendStringRs485("WARN CAP STOP DEFERRED\r\n");
  }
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

static void HandleCommandClear(void) 
{
  if(g_log_geometry_ok == 0U) 
  {
    AppSendStringRs485("ERR GEOM\r\n"); 
    return; 
  }

  if((g_app_state == APP_STATE_CAPTURING) || (g_app_state == APP_STATE_PLAYING)) 
  {
    AppSendStringRs485("ERR BUSY\r\n"); 
    return; 
  }

  g_clear_request = 1U; 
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

static void PushCommandByte(char ch) 
{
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

  if(CommandWindowEquals("CAPS") != 0U) 
  {
    AppSendCommandFeedback(0U); 
    HandleCommandCaps(); 
  }
  else if(CommandWindowEquals("STOP") != 0U) 
  {
    AppSendCommandFeedback(1U); 
    HandleCommandStop(); 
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
    AppSendCommandFeedback(3U); 
    HandleCommandClear(); 
  }
  else if(CommandWindowEquals("STAT") != 0U) 
  {
    AppSendCommandFeedback(4U); 
    AppSendStatus(); 
  }
  else if(CommandWindowEquals("NAND") != 0U)
  {
    HandleCommandNandHealth();
  }
}

void ServiceCommandRx(void) 
{
  Uint16 rx; 
  Uint16 guard; 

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
}

static void ServiceIdleCommands(void) 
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

static Uint16 WaitForAds1278FrameSync(void) 
{
  Uint32 wait_start_ms;
  Uint32 poll_count;

  wait_start_ms = CpuTimer0.Count;
  poll_count = 0UL;

  while(GpioDataRegs.GPBDAT.bit.GPIO50 == 1) 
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

  while(GpioDataRegs.GPBDAT.bit.GPIO50 == 0) 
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

/*
 * EnsureAds1278StreamRunning() intentionally stays in main.c for now.
 *
 * This function is a capture-runtime guard used before segment acquisition.
 * It starts the ADS1278 stream when needed and waits for frame synchronization,
 * while also participating in the upper-layer capture state flow through
 * g_ads1278_stream_started and ServiceCaptureState(). Moving it directly into
 * ads1278_capture would be safe only after the pure ADS1278 start/sync helper
 * is separated from app runtime state. For now, keep this coordinator in main.c.
 */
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

/*
 * WaitForNextSegmentInterval() intentionally stays in main.c for now.
 *
 * This function is an upper-layer capture scheduling helper. It waits between
 * captured segments while continuing to service the command receiver so STOP
 * can take effect during the interval. Moving it directly into ads1278_capture
 * would make the ADS1278 module depend on command reception, stop-request
 * state and timer/delay policy. A future app_capture or app_runtime module
 * should first define controlled interfaces for STOP requests, command polling
 * and timing before moving this function.
 */
static Uint16 WaitForNextSegmentInterval(Uint32 segment_start_ms) 
{
  while(((Uint32)(CpuTimer0.Count - segment_start_ms) < SEG_INTERVAL_MS) && 
        (g_stop_request == 0U)) 
  {
    ServiceCommandRx(); 
    Delay_nMS(1U); 
  }

  return (g_stop_request == 0U); 
}

static void AppReportSaveRecovery(void)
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

static void AppReportScanRecovery(void)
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

/*
 * ServiceCaptureState() intentionally stays in main.c for now.
 *
 * This function is an upper-layer capture state coordinator. It depends on
 * app_state_t / APP_STATE_*, stop requests, ADS1278 segment acquisition,
 * NAND save and verify paths, RS485 error acknowledgements, fail-code state,
 * and segment interval timing. Moving it directly into ads1278_capture would
 * make the ADS1278 module depend on NAND, RS485, command state and app runtime
 * state. A future app_capture or app_runtime module should first define a
 * controlled app-state interface before moving this function.
 */
static void ServiceCaptureState(void) 
{
  Uint32 actual_words; 
  Uint32 saved_seg_idx; 
  Uint32 segment_start_ms; 
  Uint16 capture_status;

  if(g_next_seg_idx >= Log_MaxSegments()) 
  {
    StopSampling(); 
    ADS1278_OnOff(OFF); 
    g_app_state = APP_STATE_FULL; 
    AppSendStringRs485("ERR FULL\r\n"); 
    return; 
  }

  segment_start_ms = CpuTimer0.Count; 
  CaptureBusy_Set(1U); 
  actual_words = AcquireSegmentUntilFullOrStop(); 
  capture_status = ADS1278_GetLastCaptureStatus();
  actual_words = AlignDownToFrameWords(actual_words); 

  if(capture_status == ADS1278_CAPTURE_STATUS_STOPPED)
  {
    g_stop_after_pair = 0U;
    CaptureBusy_Set(0U);
    g_app_state = APP_STATE_IDLE;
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

    actual_words = SEG_WORDS; 
    saved_seg_idx = g_next_seg_idx; 
    FlagWrRdOK = Save_capture_to_Nand((const Uint16 *)ADS1278_WrPage, actual_words); 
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
    g_stop_after_pair = 0U;
    g_stop_request = 0U;
    g_app_state = APP_STATE_IDLE;
    AppSendStringRs485("ACK STOP DONE\r\n");
  }
  else if(g_stop_request != 0U) 
  {
    g_stop_after_pair = 0U;
    g_app_state = APP_STATE_IDLE; 
  }
  else 
  {
    g_wait_start_ms = segment_start_ms; 
    WaitForNextSegmentInterval(segment_start_ms); 
    if(g_stop_request != 0U) 
    {
      g_stop_after_pair = 0U;
      g_app_state = APP_STATE_IDLE; 
    }
  }
}

static void Init_Rs485DirGpio(void) 
{
  EALLOW; 

  GpioCtrlRegs.GPBMUX1.bit.GPIO47 = 0; 
  GpioCtrlRegs.GPBDIR.bit.GPIO47  = 1; 
  GpioCtrlRegs.GPBPUD.bit.GPIO47  = 0; 
  GpioDataRegs.GPBCLEAR.bit.GPIO47 = 1; 

  GpioCtrlRegs.GPCMUX2.bit.GPIO80 = 0; 
  GpioCtrlRegs.GPCDIR.bit.GPIO80  = 1; 
  GpioCtrlRegs.GPCPUD.bit.GPIO80  = 0; 
  GpioDataRegs.GPCCLEAR.bit.GPIO80 = 1; 

  GpioCtrlRegs.GPCMUX2.bit.GPIO81 = 0; 
  GpioCtrlRegs.GPCDIR.bit.GPIO81  = 1; 
  GpioCtrlRegs.GPCPUD.bit.GPIO81  = 0; 
  GpioDataRegs.GPCCLEAR.bit.GPIO81 = 1; 

  EDIS; 
}

void Init_GPIO_ADS1278_NAND(void) 
{
  EALLOW; 
  GpioCtrlRegs.GPAMUX1.bit.GPIO10 = 0; 
  GpioCtrlRegs.GPADIR.bit.GPIO10  = 1; 
  GpioCtrlRegs.GPAPUD.bit.GPIO10  = 1; 
  GpioDataRegs.GPACLEAR.bit.GPIO10 = 1; 

  GpioCtrlRegs.GPAMUX1.bit.GPIO11 = 0; 
  GpioCtrlRegs.GPADIR.bit.GPIO11  = 1; 
  GpioCtrlRegs.GPAPUD.bit.GPIO11  = 1; 
  GpioDataRegs.GPASET.bit.GPIO11   = 1; 
  GpioDataRegs.GPACLEAR.bit.GPIO11 = 1; 

  GpioCtrlRegs.GPBMUX2.bit.GPIO50 = 0; 
  GpioCtrlRegs.GPBDIR.bit.GPIO50  = 0; 
  GpioCtrlRegs.GPBPUD.bit.GPIO50  = 0; 

  GpioCtrlRegs.GPBMUX2.bit.GPIO51 = 0; 
  GpioCtrlRegs.GPBDIR.bit.GPIO51  = 1; 
  GpioCtrlRegs.GPBPUD.bit.GPIO51  = 0; 
  GpioDataRegs.GPBSET.bit.GPIO51  = 1; 

  GpioCtrlRegs.GPBMUX2.bit.GPIO57 = 0; 
  GpioCtrlRegs.GPBDIR.bit.GPIO57  = 1; 
  GpioCtrlRegs.GPBPUD.bit.GPIO57  = 0; 
  GpioDataRegs.GPBCLEAR.bit.GPIO57 = 1; 

  GpioCtrlRegs.GPBMUX1.bit.GPIO34 = 0; 
  GpioCtrlRegs.GPBDIR.bit.GPIO34  = 0; 
  GpioCtrlRegs.GPBPUD.bit.GPIO34  = 0; 

  GpioCtrlRegs.GPBMUX1.bit.GPIO47 = 0; 
  GpioCtrlRegs.GPBDIR.bit.GPIO47  = 1; 
  GpioCtrlRegs.GPBPUD.bit.GPIO47  = 0; 
  GpioDataRegs.GPBCLEAR.bit.GPIO47 = 1; 

  GpioCtrlRegs.GPCMUX2.bit.GPIO80 = 0; 
  GpioCtrlRegs.GPCDIR.bit.GPIO80  = 1; 
  GpioCtrlRegs.GPCPUD.bit.GPIO80  = 0; 
  GpioDataRegs.GPCCLEAR.bit.GPIO80 = 1; 

  GpioCtrlRegs.GPCMUX2.bit.GPIO81 = 0; 
  GpioCtrlRegs.GPCDIR.bit.GPIO81  = 1; 
  GpioCtrlRegs.GPCPUD.bit.GPIO81  = 0; 
  GpioDataRegs.GPCCLEAR.bit.GPIO81 = 1; 
  EDIS; 
}

void Init_Timer0(void) 
{
  InitCpuTimers(); 
  ConfigCpuTimer(&CpuTimer0, 90.0, 1000.0); 
  CpuTimer0Regs.TCR.all = 0x4000; 
  IER |= M_INT1; 
  PieCtrlRegs.PIEIER1.bit.INTx7 = 1; 
  StartCpuTimer0(); 
}

int fputc(int ch, FILE *f) 
{
  f = f; 
#if SCIB_TEXT_OUTPUT_ENABLE 
  while(ScibRegs.SCICTL2.bit.TXRDY == 0); 
  ScibRegs.SCITXBUF=ch; 
#else 
  ch = ch; 
#endif 
  return ch; 
}

void main(void) 
{
  Uint16 nand_init_attempts;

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
  g_cmd_len = 0U; 
  InitSysCtrl(); 
  DINT; 
  IER = 0x0000; 
  IFR = 0x0000; 
  MemCopy(&RamfuncsLoadStart, &RamfuncsLoadEnd, &RamfuncsRunStart); 
  InitFlash(); 

  InitScibGpio(); 
  scib_echoback_init(); 

  InitPieCtrl(); 
  InitPieVectTable(); 

  GPIO_setPinMuxConfig(); 
  InitScibGpio(); 
  Init_GPIO_ADS1278_NAND(); 
  Init_SPI(); 
  Init_Timer0(); 
  EALLOW; 
  PieVectTable.SPIRXINTA = &spiRxFifoIsr; 
  PieVectTable.TINT0 = &cpu_timer0_isr; 
  EDIS; 

  EALLOW; 
  PieVectTable.SPIRXINTA = &spiRxFifoIsr; 
  PieCtrlRegs.PIEIER6.bit.INTx1 = 0; 

  EDIS; 

  PieCtrlRegs.PIECTRL.bit.ENPIE = 1; 
  IER |= M_INT6; 
  EINT; 
  ERTM; 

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

  Init_Rs485DirGpio();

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

  while(1) 
  {
    ServiceCommandRx(); 
    switch(g_app_state) 
    {
    case APP_STATE_IDLE: 
    case APP_STATE_FULL: 
    case APP_STATE_ERROR: 
      ServiceIdleCommands(); 
      Delay_nMS(1U); 
      break; 

    case APP_STATE_CAPTURING: 
      ServiceCaptureState(); 
      break; 

    case APP_STATE_PLAYING: 
      ServicePlaybackState(); 
      break; 

    default: 
      g_app_state = APP_STATE_ERROR; 
      break; 
    }
  }
}
