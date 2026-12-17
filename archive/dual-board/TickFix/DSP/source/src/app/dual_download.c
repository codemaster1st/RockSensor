#include "dual.h"
#include "nand_log.h"
#include "app_state.h"
#include "app_telemetry.h"
#include "playback.h"
#include "rs485_wave.h"
#include "../bsp/board.h"

/* Re-use capture memory only outside capture. Validate before sending. */
Uint16 ReadDualWave(Uint32 idx, segment_meta_t *m, Uint16 *dst)
{
  Uint16 i, b=(Uint16)(idx&1UL);
  if(!ReadSegmentMeta(idx,m)) return D_READ;
  if(m->dual.role!=LOCAL_BOARD || m->points!=SEG_POINTS ||
     m->channel_group!=ADS1278_CHANNEL_GROUP || m->total_words!=SEG_WORDS)
    return D_MISMATCH;
  if(!Log_ReadPage(idx,b,dst) ||
     !Log_ReadPage(idx,PAIR_TAIL_PAGE_INDEX,NAND_PageBuf)) return D_READ;
  for(i=0;i<SEG_TAIL_WORDS;++i)
    dst[PAIR_FIRST_PAGE_WORDS+i]=NAND_PageBuf[(b?SEG_B_TAIL_OFFSET:SEG_A_TAIL_OFFSET)+i];
  return (CRC16_Words(dst,SEG_WORDS)==m->data_crc) ? D_OK : D_CRC;
}

#ifdef ROCK_V3
/* A5 5A, version 1, type 4. Each packet has 64 bytes of metadata followed by
 * interleaved 24-bit signed data, V3 CH1..4 then V2 CH1..4, MSB first. */
static Uint16 other[SEG_WORDS];
static Uint16 out[4U+32U+16U*12U+1U];
static Uint16 serial_no;
typedef struct { Uint32 wave, first, span; Uint16 crc; } peer_info_t;

static Uint16 FetchPeer(const segment_meta_t *m, peer_info_t *p)
{
  Uint16 s,i;
  Uint32 j;
  const dual_meta_t *d=&m->dual;
  s=DualRequest(M_FETCH,d->run,d->seq,d->peer,m->seg_idx);
  if(s) return s;
  if(msg.count!=5U || msg.y!=d->peer || msg.x==0UL) return D_MISMATCH;
  p->wave=msg.x; p->crc=msg.data[0];
  p->first=Commit_GetU32(msg.data,1); p->span=Commit_GetU32(msg.data,3);
  for(j=0UL;j<SEG_WORDS;j+=CHUNK_WORDS) {
    s=DualRequest(M_CHUNK,d->run,d->seq,j,d->peer);
    if(s) return s;
    if(msg.x!=j || msg.y!=d->peer || msg.count!=CHUNK_WORDS ||
       j+msg.count>SEG_WORDS) return D_MISMATCH;
    for(i=0;i<msg.count;++i) other[j+i]=msg.data[i];
  }
  return CRC16_Words(other,SEG_WORDS)==p->crc ? D_OK : D_CRC;
}
#if SEG_WORDS % CHUNK_WORDS != 0UL
#error U31 read chunk must divide the whole segment
#endif
static void Put32(Uint16 i, Uint32 v)
{
  out[i]=(Uint16)(v>>16); out[i+1U]=(Uint16)v;
}
static Uint16 BuildFrame(const segment_meta_t *m, const peer_info_t *p, Uint16 packet)
{
  Uint16 i, j, start=packet*16U, count=1000U-start, pos=36U;
  const dual_meta_t *d=&m->dual;
  if(count>16U) count=16U;
  out[0]=0xA55AU; out[1]=0x0104U; out[2]=++serial_no; out[3]=64U+count*24U;
  Put32(4,d->run); Put32(6,d->seq);
  Put32(8,m->seg_idx); Put32(10,m->wave_id);
  Put32(12,d->peer); Put32(14,p->wave);
  Put32(16,d->first); Put32(18,d->span);
  Put32(20,p->first); Put32(22,p->span);
  Put32(24,m->interval_ms);
  out[26]=packet; out[27]=63U; out[28]=start; out[29]=count;
  out[30]=m->data_crc; out[31]=p->crc;
  out[32]=m->tv_present ? m->tv.flags : 0U;
  out[33]=m->tv.battery_mv; out[34]=m->tv.temperature_raw;
  out[35]=1000U;
  for(i=0;i<count;++i) {
    for(j=0;j<6U;++j) out[pos++]=ADS1278_WrPage[(start+i)*6U+j];
    for(j=0;j<6U;++j) out[pos++]=other[(start+i)*6U+j];
  }
  out[pos]=CRC16_Words(out,pos);
  return pos+1U;
}
static Uint16 SendFrame(Uint16 n)
{
  Uint16 i, ok=0;
  Uint32 start=CpuTimer1Regs.TIM.all;
  BOARD_RS485_TX=1;
  DELAY_US(5L);
  for(i=0;i<n*2U;++i) {
    while(ScibRegs.SCIFFTX.bit.TXFFST>=12U)
      if((Uint32)(start-CpuTimer1Regs.TIM.all)>9000000UL) goto done;
    ScibRegs.SCITXBUF=(i&1U) ? (out[i>>1]&255U) : (out[i>>1]>>8);
  }
  while(ScibRegs.SCIFFTX.bit.TXFFST || !ScibRegs.SCICTL2.bit.TXEMPTY)
    if((Uint32)(start-CpuTimer1Regs.TIM.all)>9000000UL) goto done;
  DELAY_US(15L);
  ok=1;
done:
  AppRs485RxMode();
  return ok;
}

void DualPlayback(void)
{
  Uint16 packet,s=0U;
  Uint32 idx=0, run=0, sent=0, skipped=0;
  peer_info_t peer;
  segment_meta_t m;
  serial_no=0;
  g_peer_error=0;
  if(g_dual_play==2U) {
    /* DLST must never silently return an older run after a failed write. */
    if(!g_next_seg_idx) { s=D_READ; goto done; }
    idx=g_next_seg_idx-1UL;
    if(!ReadSegmentMeta(idx,&m) || m.dual.role!=3U) { s=D_READ; goto done; }
    run=m.dual.run;
    if(!(m.dual.seq&1UL) || m.dual.seq>idx) { s=D_MISMATCH; goto done; }
    idx-=m.dual.seq;
  }
  for(;idx<g_next_seg_idx && !g_stop_request;++idx) {
    g_dump_seg_idx=idx;
    if(!ReadSegmentMeta(idx,&m) || m.dual.role!=3U) {
      if(run) { s=D_READ; goto done; }
      ++skipped;
      continue;
    }
    if(run && (m.dual.run!=run || m.dual.seq!=sent)) { s=D_MISMATCH; goto done; }
    s=ReadDualWave(idx,&m,(Uint16 *)ADS1278_WrPage);
    if(!s) s=FetchPeer(&m,&peer);
    if(!run && (s==D_CRC || s==D_MISMATCH || s==D_READ)) {
      ++skipped; s=D_OK; continue;
    }
    if(s) goto done;
    for(packet=0;packet<63U;++packet) {
      if(!SendFrame(BuildFrame(&m,&peer,packet))) { s=D_SEND; goto done; }
    }
    ++sent;
    if(ServicePlaybackRxWindow(20U)) break;
  }
  if(!sent && !g_stop_request) s=D_READ;
done:
  if(s) {
    AppSendStringRs485("ERR DPLY CODE="); AppSendHex32(s);
    AppSendStringRs485(" SEG="); AppSendHex32(idx);
    AppSendStringRs485("\r\n");
  } else if(!g_stop_request) {
    AppSendStringRs485("DUAL SENT="); AppSendHex32(sent);
    AppSendStringRs485(" SKIPPED="); AppSendHex32(skipped);
    AppSendStringRs485("\r\nACK PLAY DONE\r\n");
  }
  AppRs485RxMode();
  g_stop_request=g_stop_after_pair=g_dual_play=0;
  g_app_state=(g_next_seg_idx>=Log_MaxSegments()) ? APP_STATE_FULL : APP_STATE_IDLE;
  AppTelemetry_MakeDue();
}
#endif
