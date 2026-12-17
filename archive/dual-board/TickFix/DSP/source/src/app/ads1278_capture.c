/* GPIO50/eQEP1A counts real DRDY falling edges, including during SPI.
 * The ADC sees a new common nSYNC release on every segment. */
#include "dual.h"
#include "ads1278_capture.h"
#include "app_state.h"
#include "../bsp/board.h"

#define SYNC_BIT (1UL << 25)
#define SYNC_HIGH (GpioDataRegs.GPBDAT.all & SYNC_BIT)
#define NOW CpuTimer1Regs.TIM.all
#define POS EQep1Regs.QPOSCNT
#define PERIOD 2048UL
#define LOW_TICKS 900000UL
#define READ6() do { (void)SpiaRegs.SPIRXBUF; (void)SpiaRegs.SPIRXBUF; \
 (void)SpiaRegs.SPIRXBUF; (void)SpiaRegs.SPIRXBUF; \
 (void)SpiaRegs.SPIRXBUF; (void)SpiaRegs.SPIRXBUF; } while(0)
#define TX4() do { SpiaRegs.SPITXBUF=0U; SpiaRegs.SPITXBUF=0U; \
 SpiaRegs.SPITXBUF=0U; SpiaRegs.SPITXBUF=0U; } while(0)
#if ADS1278_FRAME_START_WORD != 0 || ADS1278_HW_FRAME_WORDS != 12 || ADS1278_FRAME_WORDS != 6
#error SPI transaction and stored group must match
#endif

volatile Uint32 g_first_cycles, g_span_cycles, g_drdy_edges;
volatile Uint32 g_discard_cycles, g_sync_width_cycles;

void Init_SPI(void)
{
  /* SPI-A master, 11.25 MHz, 12 x 16 bits. Poll the FIFO in RAM.
   * No serial parsing, Flash code or SPI ISR competes with a frame. */
  SpiaRegs.SPICCR.all = 0x000FU;
  SpiaRegs.SPICTL.all = 0x0006U;
  SpiaRegs.SPIBRR = 3U;
  SpiaRegs.SPIPRI.bit.FREE = 1;
  SpiaRegs.SPIFFTX.all=0x4040U;
  SpiaRegs.SPIFFRX.all=0x404CU;
  SpiaRegs.SPIFFCT.all=0U;
  SpiaRegs.SPIFFTX.all=0xE040U;
  SpiaRegs.SPIFFRX.all=0x604CU;
  SpiaRegs.SPICCR.bit.SPISWRESET=1;
}
void DualRelease(void)
{
  EALLOW;
  GpioCtrlRegs.GPBDIR.bit.GPIO57 = 0;
  GpioCtrlRegs.GPBPUD.bit.GPIO57 = 0;  /* passive pull-up */
  EDIS;
}
Uint16 DualAdcInit(void)
{
  DualRelease();
  EALLOW;
  SysCtrlRegs.PCLKCR3.bit.CPUTIMER1ENCLK = 1;
  SysCtrlRegs.PCLKCR1.bit.EQEP1ENCLK = 1;
  GpioCtrlRegs.GPBDIR.bit.GPIO50 = 0;
  GpioCtrlRegs.GPBQSEL2.bit.GPIO50 = 0;
  GpioCtrlRegs.GPBMUX2.bit.GPIO50 = 1;
  EDIS;
  __asm(" RPT #7 || NOP");
  CpuTimer1Regs.TCR.all=0x0010U;
  CpuTimer1Regs.PRD.all=0xFFFFFFFFUL;
  CpuTimer1Regs.TPR.all=0U;
  CpuTimer1Regs.TPRH.all=0U;
  CpuTimer1Regs.TCR.bit.FREE=1;
  CpuTimer1Regs.TCR.bit.TRB=1;
  CpuTimer1Regs.TCR.bit.TSS=0;
  EQep1Regs.QEPCTL.all=0;
  EQep1Regs.QEINT.all=0;
  EQep1Regs.QCAPCTL.all=0;
  EQep1Regs.QPOSCTL.all=0;
  EQep1Regs.QDECCTL.all=0x8900U; /* up count, one edge, inverted A */
  EQep1Regs.QPOSMAX=0xFFFFFFFFUL;
  EQep1Regs.QPOSINIT=0;
  EQep1Regs.QPOSCNT=0;
  EQep1Regs.QEPCTL.all=0x9008U;
  if(!SysCtrlRegs.PCLKCR3.bit.CPUTIMER1ENCLK || CpuTimer1Regs.TCR.bit.TSS ||
     GpioCtrlRegs.GPBMUX2.bit.GPIO50!=1U || EQep1Regs.QDECCTL.all!=0x8900U ||
     EQep1Regs.QEPCTL.bit.QPEN!=1U || EQep1Regs.QPOSMAX!=0xFFFFFFFFUL)
    return D_CONFIG;
  return D_OK;
}

#pragma CODE_SECTION(ReadBurst, ".TI.ramfunc")
static Uint16 ReadBurst(Uint32 release, Uint32 base)
{
  Uint32 event, t, previous=release, first=0UL;
  Uint16 frame;
  volatile Uint16 *dst=ADS1278_WrPage;
  /* Cycle k=1 is discarded identically. k=2..1001 give samples 0..999. */
  for(frame=1U; frame<=1001U; ++frame) {
    event=base+(Uint32)frame;
    while(POS != event) {
      if((Uint32)(previous-NOW) > (frame==1U ? 320000UL : 3500UL))
        return (frame==1U ? D_FIRST : D_DRDY);
    }
    t=NOW;
    TX4(); TX4(); TX4();
    g_drdy_edges=event-base;
    if(frame==1U) {
      g_discard_cycles=release-t;
      if(g_discard_cycles < 250000UL || g_discard_cycles > 280000UL) return D_FIRST;
    } else {
      if(previous-t < PERIOD-400UL || previous-t > PERIOD+400UL) return D_GAP;
      if(frame==2U) first=t;
    }
    previous=t;
    while(SpiaRegs.SPIFFRX.bit.RXFFST < 12U)
      if((Uint32)(t-NOW)>2100UL) return D_SPI;
    if(SpiaRegs.SPIFFRX.bit.RXFFOVF) return D_SPI;
    if(frame!=1U) {
      dst[0]=SpiaRegs.SPIRXBUF; dst[1]=SpiaRegs.SPIRXBUF;
      dst[2]=SpiaRegs.SPIRXBUF; dst[3]=SpiaRegs.SPIRXBUF;
      dst[4]=SpiaRegs.SPIRXBUF; dst[5]=SpiaRegs.SPIRXBUF;
      dst+=6;
    } else { READ6(); }
    READ6();
    if(POS != event || !SYNC_HIGH) return D_GAP;
  }
  g_first_cycles=release-first;
  g_span_cycles=first-previous;
  if(g_span_cycles < PERIOD*999UL-400UL || g_span_cycles > PERIOD*999UL+400UL) return D_GAP;
  return D_OK;
}

#pragma CODE_SECTION(TriggerAndRead, ".TI.ramfunc")
static Uint16 TriggerAndRead(void)
{
  Uint32 t, low, release, base;
  if(!SYNC_HIGH) return D_PIN;
  t=NOW;
#ifdef ROCK_V3
  /* V2 replied ARMED. Leave margin for its transmitter to turn around. */
  while((Uint32)(t-NOW)<180000UL) if(!SYNC_HIGH) return D_PIN;
  EALLOW;
  GpioDataRegs.GPBSET.all=SYNC_BIT;
  GpioCtrlRegs.GPBDIR.bit.GPIO57=1;
  EDIS;
  __asm(" RPT #20 || NOP");
  if(!SYNC_HIGH) return D_PIN;
  GpioDataRegs.GPBCLEAR.all=SYNC_BIT;
  __asm(" RPT #20 || NOP");
  if(SYNC_HIGH) return D_PIN;
#else
  while(SYNC_HIGH)
    if((Uint32)(t-NOW)>27000000UL) return D_PULSE;
#endif
  low=NOW;
  while((Uint32)(low-NOW)<180000UL) if(SYNC_HIGH) return D_PULSE;
  base=POS;
#ifdef ROCK_V3
  while((Uint32)(low-NOW)<LOW_TICKS) if(SYNC_HIGH) return D_PIN;
  GpioDataRegs.GPBSET.all=SYNC_BIT;
#endif
  while(!SYNC_HIGH)
    if((Uint32)(low-NOW)>990000UL) return D_PULSE;
  release=NOW;
  g_sync_width_cycles=low-release;
  if(g_sync_width_cycles<855000UL || g_sync_width_cycles>945000UL) return D_PULSE;
  if(POS!=base || BOARD_ADS1278_DRDY==0U) return D_NOT_QUIET;
  return ReadBurst(release,base);
}

Uint16 DualAcquire(void)
{
  Uint16 result;
  g_drdy_edges=g_first_cycles=g_span_cycles=0;
  g_discard_cycles=g_sync_width_cycles=0;
  Offset=0; FlagDatRdy=0; FlagSampling=1;
  Init_SPI();
  result=TriggerAndRead();
  FlagSampling=0;
  if(result==D_OK) { Offset=SEG_WORDS; FlagDatRdy=1; }
  else { DualRelease(); Init_SPI(); }
  return result;
}
