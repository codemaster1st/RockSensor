#include "board.h"

/*
 * Board-owned pin mux. XINTF mode 3 is the final setting used by the
 * original InitXintf16Gpio(), not the overwritten SysConfig mode 2.
 */
void Board_InitPins(void)
{
  EALLOW;

  /* Set output latches before enabling the corresponding outputs. */
  BOARD_LED_CAPTURE_CLEAR = 1;
  BOARD_LED_WAIT_CLEAR = 1;
  BOARD_ADS1278_SYNC_CLEAR = 1;
  BOARD_NAND_WP_RELEASE = 1;
  BOARD_RS485_RX = 1;
  /* Unused RS485 channels must keep their transmit drivers disabled. */
  GpioDataRegs.GPBCLEAR.bit.GPIO47 = 1;
  GpioDataRegs.GPCCLEAR.bit.GPIO81 = 1;

  GpioCtrlRegs.GPAMUX1.bit.GPIO10 = 0;
  GpioCtrlRegs.GPADIR.bit.GPIO10 = 1;
  GpioCtrlRegs.GPAPUD.bit.GPIO10 = 1;
  GpioCtrlRegs.GPAMUX1.bit.GPIO11 = 0;
  GpioCtrlRegs.GPADIR.bit.GPIO11 = 1;
  GpioCtrlRegs.GPAPUD.bit.GPIO11 = 1;

  GpioCtrlRegs.GPBMUX2.bit.GPIO50 = 0;
  GpioCtrlRegs.GPBDIR.bit.GPIO50 = 0;
  GpioCtrlRegs.GPBPUD.bit.GPIO50 = 0;
  GpioCtrlRegs.GPBMUX2.bit.GPIO51 = 0;
  GpioCtrlRegs.GPBDIR.bit.GPIO51 = 1;
  GpioCtrlRegs.GPBPUD.bit.GPIO51 = 0;
  GpioCtrlRegs.GPBMUX2.bit.GPIO57 = 0;
  GpioCtrlRegs.GPBDIR.bit.GPIO57 = 1;
  GpioCtrlRegs.GPBPUD.bit.GPIO57 = 0;

  GpioCtrlRegs.GPBMUX1.bit.GPIO47 = 0;
  GpioCtrlRegs.GPBDIR.bit.GPIO47 = 1;
  GpioCtrlRegs.GPBPUD.bit.GPIO47 = 0;
  /* U23 direction: PWM5A net is GPIO8; keep ePWM5A disconnected. */
  GpioCtrlRegs.GPAMUX1.bit.GPIO8 = 0;
  GpioCtrlRegs.GPADIR.bit.GPIO8 = 1;
  GpioCtrlRegs.GPAPUD.bit.GPIO8 = 0;
  GpioCtrlRegs.GPCMUX2.bit.GPIO81 = 0;
  GpioCtrlRegs.GPCDIR.bit.GPIO81 = 1;
  GpioCtrlRegs.GPCPUD.bit.GPIO81 = 0;

  /* SCI-B: TX GPIO18, asynchronous RX GPIO19. */
  GpioCtrlRegs.GPAPUD.bit.GPIO18 = 0;
  GpioCtrlRegs.GPAPUD.bit.GPIO19 = 0;
  GpioCtrlRegs.GPAQSEL2.bit.GPIO19 = 3;
  GpioCtrlRegs.GPAMUX2.bit.GPIO18 = 2;
  GpioCtrlRegs.GPAMUX2.bit.GPIO19 = 2;

  /* Preserve SPI-A wiring and input qualification from the linked driver. */
  GpioCtrlRegs.GPBMUX2.bit.GPIO54 = 1;
  GpioCtrlRegs.GPBMUX2.bit.GPIO55 = 1;
  GpioCtrlRegs.GPBMUX2.bit.GPIO56 = 1;
  GpioCtrlRegs.GPBPUD.bit.GPIO54 = 0;
  GpioCtrlRegs.GPBPUD.bit.GPIO55 = 0;
  GpioCtrlRegs.GPBPUD.bit.GPIO56 = 0;

  EDIS;
}

void Board_InitNandBus(void) 
{

    EALLOW; 
    SysCtrlRegs.PCLKCR3.bit.XINTFENCLK = 1; 
    EDIS; 

    EALLOW; 


    /* NAND data bus: XD0..XD15 on GPIO79..GPIO64. */
    GpioCtrlRegs.GPCMUX1.bit.GPIO64 = 3;  /* XD15 */
    GpioCtrlRegs.GPCMUX1.bit.GPIO65 = 3;  /* XD14 */
    GpioCtrlRegs.GPCMUX1.bit.GPIO66 = 3;  /* XD13 */
    GpioCtrlRegs.GPCMUX1.bit.GPIO67 = 3;  /* XD12 */
    GpioCtrlRegs.GPCMUX1.bit.GPIO68 = 3;  /* XD11 */
    GpioCtrlRegs.GPCMUX1.bit.GPIO69 = 3;  /* XD10 */
    GpioCtrlRegs.GPCMUX1.bit.GPIO70 = 3;  /* XD9 */
    GpioCtrlRegs.GPCMUX1.bit.GPIO71 = 3;  /* XD8 */
    GpioCtrlRegs.GPCMUX1.bit.GPIO72 = 3;  /* XD7 */
    GpioCtrlRegs.GPCMUX1.bit.GPIO73 = 3;  /* XD6 */
    GpioCtrlRegs.GPCMUX1.bit.GPIO74 = 3;  /* XD5 */
    GpioCtrlRegs.GPCMUX1.bit.GPIO75 = 3;  /* XD4 */
    GpioCtrlRegs.GPCMUX1.bit.GPIO76 = 3;  /* XD3 */
    GpioCtrlRegs.GPCMUX1.bit.GPIO77 = 3;  /* XD2 */
    GpioCtrlRegs.GPCMUX1.bit.GPIO78 = 3;  /* XD1 */
    GpioCtrlRegs.GPCMUX1.bit.GPIO79 = 3;  /* XD0 */
    /* Word addresses 0x220000 and 0x240000 select CLE and ALE. */
    GpioCtrlRegs.GPAMUX2.bit.GPIO31 = 3;  /* XA17 / CLE */
    GpioCtrlRegs.GPAMUX2.bit.GPIO30 = 3;  /* XA18 / ALE */
    GpioCtrlRegs.GPAPUD.bit.GPIO30 = 0;
    GpioCtrlRegs.GPBMUX1.bit.GPIO37 = 3;  /* XZCS7 / CE */
    GpioCtrlRegs.GPBMUX1.bit.GPIO38 = 3;  /* XWE0 / WE */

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
