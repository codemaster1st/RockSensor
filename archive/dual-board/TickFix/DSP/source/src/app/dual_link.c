/* Private half-duplex U31. Neither endpoint transmits unsolicited messages.
 * GPIO29 is DE and /RE. This board uses a reduced XINTF mux (no XA19). */
#include "dual.h"
#include "nand_log.h"
#include "../bsp/board.h"

#define SCI_ERRORS (ScicRegs.SCIRXST.bit.RXERROR || ScicRegs.SCIFFRX.bit.RXFFOVF)
#define RX_READY (ScicRegs.SCIFFRX.bit.RXFFST != 0U)
static Uint16 wire[LINK_WORDS];
static void ResetRx(void)
{
  ScicRegs.SCICTL1.bit.SWRESET = 0;
  ScicRegs.SCIFFRX.bit.RXFIFORESET = 0;
  ScicRegs.SCIFFRX.bit.RXFFOVRCLR = 1;
  ScicRegs.SCIFFRX.bit.RXFFINTCLR = 1;
  ScicRegs.SCIFFRX.bit.RXFIFORESET = 1;
  ScicRegs.SCICTL1.bit.SWRESET = 1;
}
void LinkInit(void)
{
  EALLOW;
  SysCtrlRegs.PCLKCR0.bit.SCICENCLK = 1;
  GpioDataRegs.GPACLEAR.all = 1UL << 29;
  GpioCtrlRegs.GPAMUX2.bit.GPIO29 = 0;
  GpioCtrlRegs.GPADIR.bit.GPIO29 = 1;
  GpioCtrlRegs.GPBPUD.bit.GPIO62 = 0;
  GpioCtrlRegs.GPBPUD.bit.GPIO63 = 0;
  GpioCtrlRegs.GPBQSEL2.bit.GPIO62 = 3;
  GpioCtrlRegs.GPBMUX2.bit.GPIO62 = 1;
  GpioCtrlRegs.GPBMUX2.bit.GPIO63 = 1;
  EDIS;
  ScicRegs.SCICTL1.all = 0x0003;
  ScicRegs.SCICCR.all = 7;
  ScicRegs.SCICTL2.all = 0;
  ScicRegs.SCIHBAUD = 0;
  ScicRegs.SCILBAUD = 48;   /* 45 MHz / (8 * 49) = 114796 baud on both ends */
  ScicRegs.SCIFFTX.all = 0xE040;
  ScicRegs.SCIFFRX.all = 0x2041;
  ScicRegs.SCIFFCT.all = 0;
  ResetRx();
}

Uint16 LinkSend(const link_frame_t *m)
{
  Uint16 n = LinkEncode(m, wire);
  Uint16 i, ok = 0U;
  Uint32 start = CpuTimer1Regs.TIM.all;
  if(!n) return 0U;
  DELAY_US(150L); /* other transmitter has time to return to RX */
  GpioDataRegs.GPASET.all = 1UL << 29;
  DELAY_US(5L);
  for(i = 0; i < n * 2U; ++i) {
    while(ScicRegs.SCIFFTX.bit.TXFFST >= 12U)
      if((Uint32)(start-CpuTimer1Regs.TIM.all) > 9000000UL) goto finish;
    ScicRegs.SCITXBUF = (i & 1U) ? (wire[i>>1] & 255U) : (wire[i>>1] >> 8);
  }
  while(ScicRegs.SCIFFTX.bit.TXFFST || !ScicRegs.SCICTL2.bit.TXEMPTY)
    if((Uint32)(start-CpuTimer1Regs.TIM.all) > 9000000UL) goto finish;
  DELAY_US(15L);
  ok = 1U;
finish:
  GpioDataRegs.GPACLEAR.all = 1UL << 29;
  if(!ok) LinkInit();
  return ok;
}

/* ms=0 is non-blocking until a byte arrives. A partial frame is always bounded. */
Uint16 LinkReceive(link_frame_t *m, Uint16 ms)
{
  Uint32 start = CpuTimer1Regs.TIM.all;
  Uint32 budget = ms ? (Uint32)ms * 90000UL : 9000000UL;
  Uint16 n = 0U, need = 28U, b;
  if(!ms && !RX_READY && !SCI_ERRORS) return 0U;
  while((Uint32)(start-CpuTimer1Regs.TIM.all) < budget) {
    if(SCI_ERRORS) { ResetRx(); break; }
    if(!RX_READY) continue;
    b = ScicRegs.SCIRXBUF.all & 255U;
    if(n==0U && b!=0xD5U) continue;
    if(n==1U && b!=0x3AU) { n = (b==0xD5U); continue; }
    if(n & 1U) wire[n>>1] |= b;
    else wire[n>>1] = b << 8;
    ++n;
    if(n == 10U) {
      if(wire[4] > CHUNK_WORDS) break;
      need = (14U + wire[4]) * 2U;
    }
    if(n == need) {
      if(LinkDecode(wire, n >> 1, m)) return 1U;
      break;
    }
  }
  ++g_link_errors;
  return 0U;
}
