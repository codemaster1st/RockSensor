#include "ads1278_capture.h"
#include "../bsp/board.h"

extern volatile int FlagDatRdy;
extern volatile int FlagSampling;
extern volatile Uint32 Offset;
extern volatile Uint16 ADS1278_WrPage[ADS1278_CAPTURE_WORDS];
extern Uint16 g_drdy_low_latched;
extern volatile Uint16 g_first_frame_pending;
extern volatile Uint16 g_stop_request;

Uint16 EnsureAds1278StreamRunning(void);
void ServiceCommandRx(void);

static volatile Uint16 g_ads1278_last_capture_status = ADS1278_CAPTURE_STATUS_OK;

#ifdef __TI_COMPILER_VERSION__
#if __TI_COMPILER_VERSION__ >= 15009000
#pragma CODE_SECTION(spiRxFifoIsr, ".TI.ramfunc")
#pragma CODE_SECTION(ServiceSamplingPump, ".TI.ramfunc")
#pragma CODE_SECTION(StartSampling, ".TI.ramfunc")
#pragma CODE_SECTION(StopSampling, ".TI.ramfunc")
#else
#pragma CODE_SECTION(spiRxFifoIsr, "ramfuncs")
#pragma CODE_SECTION(ServiceSamplingPump, "ramfuncs")
#pragma CODE_SECTION(StartSampling, "ramfuncs")
#pragma CODE_SECTION(StopSampling, "ramfuncs")
#endif
#endif

/* This unrolled ISR depends on the fixed 12-word ADC / 6-word saved frame. */
#if (ADS1278_HW_FRAME_WORDS != 12UL) || (ADS1278_FRAME_WORDS != 6UL)
#error "Update the unrolled SPI receive ISR when changing the frame layout"
#endif

/* Each expression is a volatile FIFO pop, including discarded channel words. */
#define ADS1278_DISCARD_SIX_WORDS() do { \
  (void)SpiaRegs.SPIRXBUF; (void)SpiaRegs.SPIRXBUF; \
  (void)SpiaRegs.SPIRXBUF; (void)SpiaRegs.SPIRXBUF; \
  (void)SpiaRegs.SPIRXBUF; (void)SpiaRegs.SPIRXBUF; \
} while(0)

__interrupt void spiRxFifoIsr(void)
{
  volatile Uint16 *dst;
  Uint32 next_offset;
  if(g_first_frame_pending != 0U)
  {
    ADS1278_DISCARD_SIX_WORDS();
    ADS1278_DISCARD_SIX_WORDS();
    g_first_frame_pending = 0U;
  }
  else if((FlagDatRdy == 0) &&
          (Offset <= ADS1278_CAPTURE_WORDS - ADS1278_FRAME_WORDS))
  {
    dst = &ADS1278_WrPage[Offset];
    next_offset = Offset + ADS1278_FRAME_WORDS;
#if ADS1278_FRAME_START_WORD == 6U
    ADS1278_DISCARD_SIX_WORDS();
#endif
    dst[0] = SpiaRegs.SPIRXBUF;
    dst[1] = SpiaRegs.SPIRXBUF;
    dst[2] = SpiaRegs.SPIRXBUF;
    dst[3] = SpiaRegs.SPIRXBUF;
    dst[4] = SpiaRegs.SPIRXBUF;
    dst[5] = SpiaRegs.SPIRXBUF;
#if ADS1278_FRAME_START_WORD == 0U
    ADS1278_DISCARD_SIX_WORDS();
#endif
    /* Publish progress only after all six saved words are in RAM. */
    Offset = next_offset;
    if(next_offset >= ADS1278_CAPTURE_WORDS)
    {
      FlagDatRdy = 1;
    }
  }
  else
  {
    ADS1278_DISCARD_SIX_WORDS();
    ADS1278_DISCARD_SIX_WORDS();
  }
  SpiaRegs.SPIFFRX.bit.RXFFINTCLR = 1;
  SpiaRegs.SPIFFRX.bit.RXFFOVFCLR = 1;
  PieCtrlRegs.PIEACK.all |= 0x20;
}

#undef ADS1278_DISCARD_SIX_WORDS

void Init_SPI(void)
{
  SpiaRegs.SPIFFRX.bit.RXFFIENA=1;

  SpiaRegs.SPIFFTX.all=0xE040;

 	SpiaRegs.SPIFFRX.all=0x206C;


	SpiaRegs.SPIFFCT.all=0x0;

    SpiaRegs.SPICCR.bit.SPISWRESET = 0;
    SpiaRegs.SPICCR.all = 0x000F;
    SpiaRegs.SPICCR.bit.CLKPOLARITY = 0;
    SpiaRegs.SPICTL.all = 0x0006;
    SpiaRegs.SPICTL.bit.CLK_PHASE = 0;
    SpiaRegs.SPIBRR = 0x0003;
    SpiaRegs.SPIPRI.bit.FREE = 1;
    SpiaRegs.SPICCR.bit.SPILBK = 0;
    SpiaRegs.SPICCR.bit.SPISWRESET = 1;
}

void ADS1278_OnOff(int FlagOn)
{
  if(FlagOn==ON)
    BOARD_ADS1278_SYNC_SET   = 1;
  else
    BOARD_ADS1278_SYNC_CLEAR = 1;
}

Uint16 StartSampling(void)
{
  Uint16 sync_status;

  FlagSampling = 0;
  FlagDatRdy = 0;
  Offset = 0U;
  g_drdy_low_latched = 0U;
  g_first_frame_pending = 1U;
  g_ads1278_last_capture_status = ADS1278_CAPTURE_STATUS_OK;

  sync_status = EnsureAds1278StreamRunning();
  if(sync_status != ADS1278_CAPTURE_STATUS_OK)
  {
    g_ads1278_last_capture_status = sync_status;
    return 0U;
  }

  EALLOW;
  SpiaRegs.SPIFFTX.bit.TXFIFO = 1;
  SpiaRegs.SPIFFRX.bit.RXFIFORESET = 0;
  SpiaRegs.SPIFFRX.bit.RXFIFORESET = 1;
  SpiaRegs.SPIFFRX.bit.RXFFOVFCLR = 1;
  SpiaRegs.SPIFFRX.bit.RXFFINTCLR = 1;
  PieCtrlRegs.PIEIER6.bit.INTx1 = 1;
  EDIS;

  FlagSampling = 1;
  return 1U;
}

void StopSampling(void)
{
  FlagSampling = 0;
  g_drdy_low_latched = 0U;

  EALLOW;
  PieCtrlRegs.PIEIER6.bit.INTx1 = 0;
  SpiaRegs.SPIFFTX.bit.TXFIFO = 1;
  SpiaRegs.SPIFFRX.bit.RXFFOVFCLR = 1;
  SpiaRegs.SPIFFRX.bit.RXFFINTCLR = 1;
  EDIS;
}

void ServiceSamplingPump(void)
{
  if(FlagSampling != 1)
  {
    g_drdy_low_latched = 0U;
    return;
  }

  if(BOARD_ADS1278_DRDY != 0)
  {
    g_drdy_low_latched = 0U;
    return;
  }

  if(g_drdy_low_latched != 0U)
  {
    return;
  }

  g_drdy_low_latched = 1U;
  if(BOARD_ADS1278_DRDY == 0)
  {
    SpiaRegs.SPITXBUF = 0x0000;
    SpiaRegs.SPITXBUF = 0x0000;
    SpiaRegs.SPITXBUF = 0x0000;
    SpiaRegs.SPITXBUF = 0x0000;
    SpiaRegs.SPITXBUF = 0x0000;
    SpiaRegs.SPITXBUF = 0x0000;
    SpiaRegs.SPITXBUF = 0x0000;
    SpiaRegs.SPITXBUF = 0x0000;
    SpiaRegs.SPITXBUF = 0x0000;
    SpiaRegs.SPITXBUF = 0x0000;
    SpiaRegs.SPITXBUF = 0x0000;
    SpiaRegs.SPITXBUF = 0x0000;
    SpiaRegs.SPIFFTX.bit.TXFIFO = 1;
  }
}

Uint32 AcquireSegmentUntilFullOrStop(void)
{
  Uint32 last_progress_ms;
  Uint32 last_offset;
  Uint32 poll_count;

  if(StartSampling() == 0U)
  {
    return Offset;
  }

  last_progress_ms = CpuTimer0.Count;
  last_offset = Offset;
  poll_count = 0UL;

  while((FlagDatRdy == 0) && (g_stop_request == 0U))
  {
    ServiceCommandRx();
    ServiceSamplingPump();

    if(Offset != last_offset)
    {
      last_offset = Offset;
      last_progress_ms = CpuTimer0.Count;
      poll_count = 0UL;
    }
    else
    {
      poll_count++;
      if(((Uint32)(CpuTimer0.Count - last_progress_ms) >=
          ADS1278_NO_PROGRESS_TIMEOUT_MS) ||
         (poll_count >= ADS1278_WAIT_POLL_LIMIT))
      {
        g_ads1278_last_capture_status =
          ADS1278_CAPTURE_STATUS_NO_PROGRESS_TIMEOUT;
        break;
      }
    }
  }

  if((g_stop_request != 0U) && (FlagDatRdy == 0))
  {
    g_ads1278_last_capture_status = ADS1278_CAPTURE_STATUS_STOPPED;
  }

  StopSampling();
  return Offset;
}

Uint16 ADS1278_GetLastCaptureStatus(void)
{
  return g_ads1278_last_capture_status;
}
