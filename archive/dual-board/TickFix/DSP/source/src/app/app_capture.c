/* One run, one cross-board sequence per shared nSYNC. Physical NAND
 * addresses may differ. No peer polling in the 1001-frame acquisition. */
#include "dual.h"
#include "app_state.h"
#include "app_config.h"
#include "app_command.h"
#include "app_telemetry.h"
#include "app_storage.h"
#include "nand_log.h"
#include "tem_vol_detec.h"
#include "rs485_wave.h"
#include "../bsp/board.h"
#include "../bsp/board_time.h"

volatile Uint16 g_dual_role, g_dual_error, g_peer_error, g_dual_phase, g_dual_play;
volatile Uint32 g_dual_run, g_dual_seq, g_dual_saved, g_peer_next, g_link_errors;
link_frame_t msg;
static Uint16 config_error;
static Uint32 peer_index;
#ifdef ROCK_V2
static Uint32 last_ms;
static Uint16 staged, cached;
static segment_meta_t cache;
#else
static Uint16 tag, tv_fresh;
static Uint32 nonce;
#endif

static void ResetTiming(void)
{
  g_first_cycles=g_span_cycles=g_drdy_edges=0UL;
  g_discard_cycles=g_sync_width_cycles=0UL;
}

void DualInit(void)
{
  g_dual_role=LOCAL_BOARD;
  g_dual_run=g_dual_seq=g_dual_saved=g_peer_next=g_link_errors=0UL;
  ResetTiming();
  g_peer_error=g_dual_phase=g_dual_play=0U;
  peer_index=0;
#ifdef ROCK_V2
  staged=cached=0;
  last_ms=0;
#else
  tag=0; nonce=0;
#endif
  config_error=DualAdcInit();
  g_dual_error=config_error;
  LinkInit();
}

#ifdef ROCK_V2
static Uint16 CanStart(void)
{
  if(config_error || !g_log_geometry_ok || g_fail_code==FAIL_SCAN_READ_PAGE) return D_CONFIG;
  if(g_app_state==APP_STATE_FULL || g_next_seg_idx+2UL>Log_MaxSegments()) return D_FULL;
  if(g_app_state!=APP_STATE_IDLE) return D_STATE;
  if(g_pair_pending || (g_next_seg_idx & 1UL)) return D_PENDING;
  return D_OK;
}
#endif

static Uint16 StoreLocal(void)
{
  segment_tv_t tv={0};
  dual_meta_t d;
  if(!FlagDatRdy || Offset!=SEG_WORDS || g_drdy_edges!=1001UL) return D_DRDY;
  if(((g_next_seg_idx^g_dual_seq)&1UL) ||
     (g_pair_pending!=(Uint16)(g_dual_seq&1UL))) return D_PENDING;
  tv.sampled_ms=CpuTimer0.Count;
#ifdef ROCK_V3
  if(tv_fresh) {
    const TemVolSample *p=TemVol_GetSample();
    tv.battery_mv=p->battery_mv; tv.temperature_raw=p->temperature_raw;
    tv.flags=SEG_TV_VALID_FLAG; tv.sampled_ms=p->updated_ms;
  }
#endif
  d.role=LOCAL_BOARD; d.run=g_dual_run; d.seq=g_dual_seq;
  d.peer=peer_index; d.first=g_first_cycles; d.span=g_span_cycles;
  if(!Save_capture_to_Nand((const Uint16 *)ADS1278_WrPage,SEG_WORDS,
                           g_capture_wait_ms,&tv,&d)) {
    /* On write failure do not write again in this boot; rescan on reset. */
    g_app_state=APP_STATE_ERROR;
    return D_SAVE;
  }
  /* The baseline counts the pending A provisionally. Publish only complete pairs. */
  if(!g_pair_pending) g_dual_saved+=2UL;
  return D_OK;
}

static void EndLocal(Uint16 err)
{
  DualRelease();
  CaptureBusy_Set(0);
  if(g_pair_pending) {
    /* Header A exists but was not committed. Never reuse a programmed page. */
    if(g_wave_count) --g_wave_count;
    SkipFailedWriteSegment();
  }
  g_dual_phase=0;
  g_dual_error=err;
  g_stop_request=g_stop_after_pair=0;
  if(g_app_state!=APP_STATE_ERROR)
    g_app_state=(g_next_seg_idx>=Log_MaxSegments()) ? APP_STATE_FULL : APP_STATE_IDLE;
}

#ifdef ROCK_V2
/* The data remain cached in WrPage during a FETCH/CHUNK sequence only. */
extern Uint16 ReadDualWave(Uint32 idx, segment_meta_t *meta, Uint16 *buf);

static Uint16 SlaveCommand(Uint16 op, Uint32 x, Uint32 y)
{
  Uint16 i, s;
  if(op==M_PROBE) {
    msg.x=g_next_seg_idx; msg.y=g_wave_count;
    msg.count=14; msg.data[0]=g_app_state; msg.data[1]=g_dual_error;
    msg.data[2]=g_fail_code; msg.data[3]=g_pair_pending;
    Commit_SetU32(msg.data,4,g_dual_run);
    Commit_SetU32(msg.data,6,g_dual_saved);
    Commit_SetU32(msg.data,8,g_drdy_edges);
    Commit_SetU32(msg.data,10,g_first_cycles);
    Commit_SetU32(msg.data,12,g_span_cycles);
    return D_OK;
  }
  if(op==M_OPEN) {
    s=CanStart();
    if(s) return s;
    if(!msg.run || msg.seq || (x&1UL) || y<CAPTURE_WAIT_MIN_MS) return D_STATE;
    cached=staged=0;
    ResetTiming();
    g_dual_run=msg.run; g_dual_saved=g_dual_seq=0;
    g_dual_error=0;
    g_capture_wait_ms=y; peer_index=x;
    g_app_state=APP_STATE_CAPTURING;
    g_dual_phase=1;
    msg.x=g_next_seg_idx; msg.y=g_wave_count;
    return D_OK;
  }
  if(op==M_FETCH || op==M_CHUNK) {
    if(!g_log_geometry_ok || g_dual_phase || g_pair_pending) return D_STATE;
    if(op==M_FETCH) {
      cached=0;
      if(x>=g_next_seg_idx) return D_READ;
      s=ReadDualWave(x,&cache,(Uint16 *)ADS1278_WrPage);
      if(s) return s;
      if(cache.dual.role!=2U || cache.dual.run!=msg.run ||
         cache.dual.seq!=msg.seq || cache.dual.peer!=y) return D_MISMATCH;
      cached=1; msg.x=cache.wave_id; msg.y=cache.seg_idx;
      msg.count=5; msg.data[0]=cache.data_crc;
      Commit_SetU32(msg.data,1,cache.dual.first);
      Commit_SetU32(msg.data,3,cache.dual.span);
      return D_OK;
    }
    if(!cached || cache.dual.run!=msg.run || cache.dual.seq!=msg.seq ||
       cache.seg_idx!=y || x>=SEG_WORDS || (x%CHUNK_WORDS)!=0U) return D_MISMATCH;
    msg.count=(Uint16)((SEG_WORDS-x<CHUNK_WORDS)?SEG_WORDS-x:CHUNK_WORDS);
    for(i=0;i<msg.count;++i) msg.data[i]=ADS1278_WrPage[x+i];
    return D_OK;
  }
  if(!g_dual_phase || msg.run!=g_dual_run) return D_STATE;
  if(op==M_ABORT) {
    staged=0;
    EndLocal(g_dual_error ? g_dual_error : D_STATE);
    return D_OK;
  }
  if(msg.seq!=g_dual_seq) return D_MISMATCH;
  if(op==M_CLOSE) {
    if(staged || g_pair_pending || (g_dual_seq&1UL)) return D_PENDING;
    EndLocal(D_OK);
    return D_OK;
  }
  if(x!=g_next_seg_idx || y!=peer_index || (x&1UL)!=(msg.seq&1UL)) return D_MISMATCH;
  if(op==M_ARM) {
    if(staged || g_dual_phase!=1U) return D_STATE;
    if(x+((x&1UL)?1UL:2UL)>Log_MaxSegments()) return D_FULL;
    if(GpioCtrlRegs.GPBDIR.bit.GPIO57 || !GpioDataRegs.GPBDAT.bit.GPIO57) return D_PIN;
    g_dual_phase=2; CaptureBusy_Set(1U);
    return D_OK;
  }
  if(op!=M_STORE || !staged || g_dual_phase!=3U) return D_STATE;
  staged=0;
  s=g_dual_error;
  if(!s) s=StoreLocal();
  if(s) { EndLocal(s); return s; }
  ++peer_index;
  ++g_dual_seq;
  msg.x=g_next_seg_idx; msg.y=g_dual_saved;
  g_dual_phase=1;
  CaptureBusy_Set(0);
  return D_OK;
}
void DualPoll(void)
{
  Uint16 op, s;
  Uint32 window=6000UL;
  if(g_dual_phase==1U)
    window=(g_capture_wait_ms>0xFFFFD000UL) ? 0xFFFFFFFFUL : g_capture_wait_ms+10000UL;
  if(g_dual_phase && (Uint32)(CpuTimer0.Count-last_ms)>window) {
    staged=0; EndLocal(D_EXPIRED);
  }
  Led_SetWait((Uint16)(g_app_state==APP_STATE_IDLE));
  if(!LinkReceive(&msg,0U)) return;
  op=msg.op;
  if((op&M_REPLY) || msg.count || msg.status) return;
  s=SlaveCommand(op,msg.x,msg.y);
  msg.status=s; msg.op=op|M_REPLY;
  if(!LinkSend(&msg)) {
    ++g_link_errors;
    if(g_dual_phase) { staged=0; EndLocal(D_SEND); }
    return;
  }
  if(!s && op==M_ARM) {
    g_dual_error=DualAcquire();
    staged=1;
    g_dual_phase=3;
  }
  if(!s && op!=M_PROBE) last_ms=CpuTimer0.Count;
}
#else

Uint16 DualRequest(Uint16 op, Uint32 run, Uint32 seq, Uint32 x, Uint32 y)
{
  Uint16 ms=(op==M_STORE || op==M_FETCH) ? 2000U : 350U;
  msg.run=run; msg.seq=seq; msg.x=x; msg.y=y;
  msg.op=op; msg.tag=++tag; msg.status=msg.count=0U;
  if(!LinkSend(&msg)) { ++g_link_errors; return D_SEND; }
  if(!LinkReceive(&msg,ms)) return D_TIMEOUT;
  if(msg.op!=(M_REPLY|op) || msg.tag!=tag || msg.run!=run || msg.seq!=seq) {
    ++g_link_errors; return D_LINK;
  }
  if(msg.status) { g_peer_error=msg.status; return msg.status; }
  return D_OK;
}

void DualStatus(void)
{
  Uint16 s=DualRequest(M_PROBE,0UL,0UL,0UL,0UL);
  if(!s && msg.count!=14U) s=D_LINK;
  AppSendStringRs485("DUAL LINK="); AppSendHex32(s);
  if(!s) {
    g_peer_next=msg.x;
    AppSendStringRs485(" V2_NEXT="); AppSendHex32(msg.x);
    AppSendStringRs485(" V2_WAVES="); AppSendHex32(msg.y);
    AppSendStringRs485(" V2_STATE="); AppSendHex32(msg.data[0]);
    AppSendStringRs485(" V2_ERR="); AppSendHex32(msg.data[1]);
    AppSendStringRs485(" V2_FAIL="); AppSendHex32(msg.data[2]);
  }
  AppSendStringRs485(" RUN="); AppSendHex32(g_dual_run);
  AppSendStringRs485(" SAVED="); AppSendHex32(g_dual_saved);
  AppSendStringRs485(" ERR="); AppSendHex32(g_dual_error);
  AppSendStringRs485("\r\n");
  if(!s) {
    AppSendStringRs485("SYNC RUN2="); AppSendHex32(Commit_GetU32(msg.data,4));
    AppSendStringRs485(" SAVED2="); AppSendHex32(Commit_GetU32(msg.data,6));
    AppSendStringRs485(" E3="); AppSendHex32(g_drdy_edges);
    AppSendStringRs485(" E2="); AppSendHex32(Commit_GetU32(msg.data,8));
    AppSendStringRs485(" F3="); AppSendHex32(g_first_cycles);
    AppSendStringRs485(" F2="); AppSendHex32(Commit_GetU32(msg.data,10));
    AppSendStringRs485(" SP3="); AppSendHex32(g_span_cycles);
    AppSendStringRs485(" SP2="); AppSendHex32(Commit_GetU32(msg.data,12));
    AppSendStringRs485("\r\n");
  }
}

static Uint16 OpenMaster(void)
{
  Uint16 s;
  if(config_error || g_fail_code==FAIL_SCAN_READ_PAGE) return D_CONFIG;
  if(g_pair_pending || (g_next_seg_idx&1UL)) return D_PENDING;
  if(g_next_seg_idx+2UL>Log_MaxSegments()) return D_FULL;
  g_peer_error=g_dual_error=0;
  g_dual_saved=g_dual_seq=0;
  ResetTiming();
  /* Identity is paired with both physical log indices and sequence, not a UTC timestamp. */
  nonce+=0x9E3779B9UL;
  g_dual_run=CpuTimer1Regs.TIM.all ^ (g_next_seg_idx*2654435761UL) ^ nonce;
  if(!g_dual_run) g_dual_run=1UL;
  g_dual_phase=1;
  s=DualRequest(M_OPEN,g_dual_run,0UL,g_next_seg_idx,g_capture_wait_ms);
  if(s) return s;
  if(msg.count || (msg.x&1UL)) return D_MISMATCH;
  peer_index=g_peer_next=msg.x;
  return D_OK;
}

static void FinishMaster(Uint16 s)
{
  Uint16 err;
  if(!s && g_dual_phase)
    s=DualRequest(M_CLOSE,g_dual_run,g_dual_seq,0,0);
  err=g_peer_error;
  if(s && g_dual_phase) {
    DualRelease();
    (void)DualRequest(M_ABORT,g_dual_run,g_dual_seq,0,0);
    g_peer_error=err;
  }
  EndLocal(s);
  ServiceDeferredStopFeedback();
  if(s) {
    AppSendStringRs485("ERR DUAL CODE="); AppSendHex32(s);
    AppSendStringRs485(" PEER="); AppSendHex32(g_peer_error);
    AppSendStringRs485(" SEQ="); AppSendHex32(g_dual_seq);
    AppSendStringRs485("\r\n");
  } else {
    AppSendStringRs485("DUAL DONE RUN="); AppSendHex32(g_dual_run);
    AppSendStringRs485(" SAVED="); AppSendHex32(g_dual_saved);
    AppSendStringRs485("\r\nACK STOP DONE\r\n");
  }
}

void DualCaptureService(void)
{
  Uint16 s;
  if((g_stop_request || g_stop_after_pair) && !g_pair_pending) {
    if(!g_dual_phase) { g_dual_saved=g_dual_seq=g_dual_run=0; }
    FinishMaster(D_OK); return;
  }
  if(!g_dual_phase) {
    s=OpenMaster();
    if(s) { FinishMaster(s); return; }
  }
  if(g_next_seg_idx>=Log_MaxSegments()) { FinishMaster(D_FULL); return; }
  CaptureBusy_Set(1);
  g_dual_phase=2;
  s=DualRequest(M_ARM,g_dual_run,g_dual_seq,peer_index,g_next_seg_idx);
  if(!s && (msg.x!=peer_index || msg.y!=g_next_seg_idx || msg.count)) s=D_MISMATCH;
  if(!s) s=DualAcquire();
  if(!s) {
    g_dual_phase=3;
    tv_fresh=TemVol_Read();
    Delay_nMS(5U);
    s=DualRequest(M_STORE,g_dual_run,g_dual_seq,peer_index,g_next_seg_idx);
    DualRelease(); /* both ADC reads have finished, passive during the gap */
    if(!s && (msg.count || msg.x!=peer_index+1UL ||
        msg.y!=((g_dual_seq+1UL)&~1UL))) s=D_MISMATCH;
    if(!s) s=StoreLocal();
  }
  if(s) { FinishMaster(s); return; }
  g_peer_next=++peer_index;
  ++g_dual_seq;
  g_dual_phase=1;
  CaptureBusy_Set(0);
  AppReportSaveRecovery();
  g_wait_start_ms=CpuTimer0.Count;
  do {
    ServiceCommandRx(); ServiceDeferredStopFeedback();
    if(g_stop_request || g_stop_after_pair) {
      if(!g_pair_pending) FinishMaster(D_OK);
      return; /* A is pending, so the next call captures the common B. */
    }
    ServiceTemVol(1U,g_wait_start_ms,g_capture_wait_ms);
    Delay_nMS(1U);
  } while((Uint32)(CpuTimer0.Count-g_wait_start_ms)<g_capture_wait_ms);
}
#endif
