"""Build both role state machines and real storage/packet codecs with a RAM NAND and simulated peripherals."""
from pathlib import Path
import re, sys, os, subprocess, shutil

here = Path(__file__).resolve().parent
src = here.parent / "RockSensor_DSP/src/app"
zig = sys.argv[1] if len(sys.argv) > 1 else shutil.which("zig") or here.parents[1] / "validation_tools_20261026/ziglang/zig.exe"
os.environ.update(ZIG_GLOBAL_CACHE_DIR=str(here/"zig_global"), ZIG_LOCAL_CACHE_DIR=str(here/"zig_cache"))
def raw(name):
    return re.sub(r"^#include[^\n]*", "", (src / name).read_text(encoding="utf-8"), flags=re.M)

def cut(s, a, b=""):
    i = s.index(a)
    return s[i:s.index(b, i) if b else None]

n = raw("nand_log.c")
d = raw("dual_download.c")
h = raw("nand_log.h")
c = r"""
typedef unsigned short Uint16;
typedef unsigned int Uint32;
typedef unsigned char Uint8;
#define DSP28_PLLCR 6
#define DSP28_DIVSEL 2
#define CAPTURE_WAIT_MIN_MS 100UL
#define NAND_GENERIC_FAIL 2
#define NAND_SUCCESS 0
typedef int nand_addr_t;
void *memset(void *p, int val, unsigned long n) {
    unsigned char *q=p; while(n--) *q++=(unsigned char)val; return p;
}
void *memcpy(void *p,const void *src,unsigned long n) {
    unsigned char *q=p; const unsigned char *s=src; while(n--) *q++=*s++; return p;
}
""" + raw("dual.h") + raw("ads1278_capture.h") + cut(h, "#define NAND_PAGE_MAIN_BYTES", "#define LOG_CLEAR_FAIL_NONE") + cut(n,"#define SEG_TV_MAGIC ", "extern struct parameter") + cut(raw("app_state.h"),"typedef enum", "} app_state_t;") + "} app_state_t;\n"
c += r"""
static Uint32 g_dump_seg_idx, g_wave_count,g_next_seg_idx, g_next_wave_id, g_pair_seg_a_idx, g_pair_seg_a_wave_id;
static Uint16 g_pair_pending,g_pair_seg_a_data_crc,NandWriteStatus,NandWritePages;
static Uint16 NAND_PageBuf[4096], g_pair_tail_a[SEG_TAIL_WORDS+SEG_COMMIT_RECORD_WORDS];
static Uint32 g_scan_hole_pair_count,g_scan_last_hole_seg;
static int FlagWrRdOK,FlagDatRdy,g_last_save_recovery;
static Uint16 g_app_state,g_fail_code,g_stop_after_pair,g_stop_request,g_log_geometry_ok=1;
static Uint32 g_capture_wait_ms=100,g_wait_start_ms,Offset;
static Uint16 ADS1278_WrPage[6000], pages[48][4096];
static Uint32 writes, failwrite, failadc, stopat;
volatile Uint32 g_first_cycles,g_span_cycles,g_drdy_edges;
volatile Uint32 g_discard_cycles,g_sync_width_cycles;
struct {Uint32 Count;} CpuTimer0;
struct {struct {Uint32 all;} TIM;} CpuTimer1Regs;
struct {struct {struct {Uint16 GPIO57;} bit;} GPBDIR, GPBDAT;} GpioCtrlRegs,GpioDataRegs;
static void CaptureFailure(Uint16 f,Uint32 a,Uint16 b,Uint16 c,Uint16 d,Uint16 e,Uint32 i){g_fail_code=f;}
static void Log_SaveRecoveryInit(int *x){}
static Uint32 Log_MaxSegments(void){return 32;}
static Uint32 Log_SegmentsPerBlock(void){return 84;}
static Uint32 Log_PairsPerBlock(void){return 42;}
static Uint16 Log_GetSegAddr(Uint32 i,Uint16 b,int *addr){return i<32;}
static Uint16 Log_EraseBlockForSegment(Uint32 idx){return idx==0;}
static Uint16 Log_ProgramPage(Uint32 idx,Uint16 b,Uint16 *v){
  if(idx>=32 || b>2 || failwrite==writes+1) return 0;
  Uint16 *p=pages[3*(idx/2)+b];
  for(int i=0;i<4096;i++) if(p[i]!=0xffff) __builtin_trap();
  memcpy(p,v,8192); writes++; return 1;
}
static Uint16 Log_ReadPage(Uint32 idx,Uint16 b,Uint16 *v){
  if(idx>=32 || b>2) return 0;
  memcpy(v,pages[3*(idx/2)+b],8192);return 1;
}
""" + cut(n,"static Uint16 CRC16_UpdateByte(","Uint16 VerifySegmentData(")
c += cut(n,"void Commit_SetU32(", "static Uint16 SegmentTVRecordCRC")
c += cut(n,"static Uint16 g_pair_tv_a[","static Uint16 g_runtime_bad_bitmap[")
c += cut(n,"static Uint16 SegmentTVRecordCRC")
c += cut(n,"int Save_capture_to_Nand(","Uint32 Log_PairsPerBlock(")
c += raw("dual_packet.c")
c += r"""
void LinkInit(void){}
__attribute__((import_module("env"),import_name("send_words"))) extern void send_words(Uint16 *,int);
__attribute__((import_module("env"),import_name("uart_words"))) extern void uart_words(Uint16 *,int);
__attribute__((import_module("env"),import_name("text_msg"))) extern void text_msg(const char *);
static Uint16 rx[LINK_WORDS],rxsize,tx[LINK_WORDS];
Uint16 *rx_addr(void){return rx;}
void rx_done(int n){rxsize=n;}
Uint16 LinkSend(const link_frame_t *f) {
   int n=LinkEncode(f,tx);if(!n) return 0;send_words(tx,n);return 1;
}
Uint16 LinkReceive(link_frame_t *f,Uint16 ms){
   int n=rxsize;rxsize=0;return LinkDecode(rx,n,f);
}
Uint16 DualAdcInit(void){return 0;}
void DualRelease(void){}
Uint16 DualAcquire(void){
  g_drdy_edges=1001; g_span_cycles=999*2048;g_first_cycles=266240+LOCAL_BOARD;
  FlagDatRdy=1; Offset=6000;
  for (int i=0;i<6000;i++)
    ADS1278_WrPage[i]=(Uint16)(i*1031+LOCAL_BOARD*19775+g_dual_seq);
  return failadc;
}
static void AppSendStringRs485(const char *p){text_msg(p);}
static void AppSendHex32(Uint32 v){
 char hex[9];hex[8]=0;
 for(int i=7;i>=0;i--){hex[i]="0123456789ABCDEF"[v&15];v>>=4;} text_msg(hex);
}
static void AppRs485RxMode(void){}
static void AppTelemetry_MakeDue(void){}
static void CaptureBusy_Set(int x){}
static void Led_SetWait(int x){}
static void ServiceCommandRx(void){if(stopat && g_dual_seq>=stopat)g_stop_after_pair=1;}
static void ServiceDeferredStopFeedback(void){}
static void AppReportSaveRecovery(void){}
static int ServicePlaybackRxWindow(int ms){return 0;}
static void ServiceTemVol(int a,int b,int e){}
static void Delay_nMS(int t){CpuTimer0.Count+=t;}
typedef struct{Uint16 battery_mv,temperature_raw;Uint32 updated_ms;} TemVolSample;
static TemVolSample tv={15430,1800,123};
static int TemVol_Read(void){return 1;}
static const TemVolSample *TemVol_GetSample(void){return &tv;}
""" + raw("app_capture.c")
c += cut(d, "Uint16 ReadDualWave(", "static Uint16 SendFrame(")
c += "static Uint16 SendFrame(Uint16 n){uart_words(out,n);return 1;}\n" + cut(d, "void DualPlayback(")
c += r"""
void boot(int clear){
 if(clear) {memset(pages,255,sizeof pages);writes=0;}
 g_app_state=0; g_fail_code=0; failwrite=failadc=stopat=0;
 GpioDataRegs.GPBDAT.bit.GPIO57=1;
 CpuTimer1Regs.TIM.all=3456789012U;
 DualInit();Scan_next_segment();
}
int monitor(int i){
 switch(i){
  case 0:return g_next_seg_idx; case 1:return g_dual_seq; case 2:return g_dual_saved;
  case 3:return g_dual_error; case 4:return g_dual_phase; case 5:return writes;
  case 6:return g_wave_count; case 7:return g_pair_pending; case 8:return g_app_state;
  case 9:return g_dual_run; case 10:return g_peer_error;
 }return -1;
}
void fault(int adc,int write){failadc=adc;failwrite=write;}
void spoil(int seg,int code){
 Uint16 *p=pages[3*(seg/2)+2]+DUAL_OFFSET+(seg&1)*DUAL_WORDS;
 if(code==1) p[9]^=1;
 if(code==2) pages[3*(seg/2)+(seg&1)][15]^=1;
 if(code==3) {p[6]+=2;segment_meta_t m;ReadSegmentMeta(seg,&m);p[12]=DualCRC(p,seg,m.wave_id,m.data_crc);}
}
void legacy(void){
 dual_meta_t d={0};
 segment_tv_t t={0};
 Save_capture_to_Nand(ADS1278_WrPage,6000,100,&t,&d);
 Save_capture_to_Nand(ADS1278_WrPage,6000,100,&t,&d);
 memset(pages[3*(g_next_seg_idx/2-1)+2]+DUAL_OFFSET,255,4*DUAL_WORDS);
}
#ifdef ROCK_V3
void acquire(int stop){g_app_state=1;stopat=stop;DualCaptureService();}
void download(int mode){g_app_state=2;g_dual_play=mode;DualPlayback();}
#else
void expire(void){CpuTimer0.Count+=20000;DualPoll();}
#endif
"""
# Exercise the production ReadBurst loops with deterministic register responses.
# POS and NOW wrap on purpose. These are functional tests, not a cycle simulator.
adc = raw("ads1278_capture.c")
c += r"""
static Uint32 tick, edge, mode, word_index, tx_requests;
static Uint32 simpos(void){
 if(((mode==4 && edge==8) || (mode==7 && edge==7))){tick+=3600;return 0xfffffff0U+edge+1;}
 if(mode==5 && edge==0){tick+=400000;return 0xfffffff0U;}
 if(edge%2==0){
   tick+=edge==0?264192:2048;
   if(edge==4 && mode==1) tick+=500;
 }
 return 0xfffffff0U+(++edge+1U)/2;
}
static Uint32 simnow(void){if(mode==2)tick+=1100;return 400000U-tick;}
static Uint16 read_fifo(void){return word_index++;}
static struct {struct {struct {Uint16 RXFFST, RXFFOVF;} bit;} SPIFFRX;} SpiaRegs;
#define POS simpos()
#define NOW simnow()
#define SYNC_HIGH (mode!=3)
#define TX4() (tx_requests+=4)
""" + cut(adc,"#define PERIOD","#define TX4()").replace("SpiaRegs.SPIRXBUF", "read_fifo()")
c += cut(adc,"static Uint16 ReadBurst(","#pragma CODE_SECTION(TriggerAndRead").replace("SpiaRegs.SPIRXBUF", "read_fifo()")
c += r"""
int burstTest(int f){
  mode=f;tick=edge=word_index=tx_requests=0;
  SpiaRegs.SPIFFRX.bit.RXFFST=f==2?0:12;
  SpiaRegs.SPIFFRX.bit.RXFFOVF=f==6;
  int ret=ReadBurst(400000U,0xfffffff0U);
  if(ret) return ret;
  if(tx_requests!=12012 || word_index!=12012 || g_drdy_edges!=1001 ||
     g_discard_cycles!=264192 || g_first_cycles!=266240 || g_span_cycles!=2045952) return 99;
  for(int k=0;k<6000;k++)
     if(ADS1278_WrPage[k]!=(k/6+1)*12+k%6) return 98;
  return 0;
}
"""
target = here/"sim.c"
target.write_text(c, encoding="utf8")
for role in ("V2", "V3"):
    subprocess.run([zig, "clang", "--target=wasm32", "-nostdlib", "-fno-builtin", "-O2",
        "-DROCK_"+role, "-c", target, "-o", here/f"{role}.o"], check=True)
    subprocess.run([zig, "wasm-ld", "--no-entry", "--export-all", here/f"{role}.o",
        "-o", here/f"{role}.wasm"], check=True)
subprocess.run(["node", here/"system_test.js"], cwd=here, check=True)
