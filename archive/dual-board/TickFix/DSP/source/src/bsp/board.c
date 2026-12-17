#include "board.h"

/*
 * 板级管脚复用配置。XINTF使用InitXintf16Gpio()最终生效的模式3，
 * 不采用已被后续配置覆盖的SysConfig模式2。
 */
void Board_InitPins(void)
{
  EALLOW;

  /* 先设置输出锁存值，再使能对应管脚输出。 */
  BOARD_LED_CAPTURE_CLEAR = 1;
  BOARD_LED_WAIT_CLEAR = 1;
  /* Both boards boot passive. Only an armed V3 may drive SYNC. */
  GpioCtrlRegs.GPBDIR.bit.GPIO57 = 0;
  BOARD_NAND_WP_RELEASE = 1;
  BOARD_RS485_RX = 1;
  GpioDataRegs.GPACLEAR.all = 1UL << 29;
  GpioCtrlRegs.GPAMUX2.bit.GPIO29 = 0;
  GpioCtrlRegs.GPADIR.bit.GPIO29 = 1;
  /* 未使用的RS485通道保持发送驱动器禁用。 */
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
  GpioCtrlRegs.GPBQSEL2.bit.GPIO57 = 0;
  GpioCtrlRegs.GPBPUD.bit.GPIO57 = 0;

  GpioCtrlRegs.GPBMUX1.bit.GPIO47 = 0;
  GpioCtrlRegs.GPBDIR.bit.GPIO47 = 1;
  GpioCtrlRegs.GPBPUD.bit.GPIO47 = 0;
  /* U23方向由PWM5A网络对应的GPIO8控制，不启用ePWM5A输出。 */
  GpioCtrlRegs.GPAMUX1.bit.GPIO8 = 0;
  GpioCtrlRegs.GPADIR.bit.GPIO8 = 1;
  GpioCtrlRegs.GPAPUD.bit.GPIO8 = 0;
  GpioCtrlRegs.GPCMUX2.bit.GPIO81 = 0;
  GpioCtrlRegs.GPCDIR.bit.GPIO81 = 1;
  GpioCtrlRegs.GPCPUD.bit.GPIO81 = 0;

  /* SCI-B：GPIO18发送，GPIO19异步接收。 */
  GpioCtrlRegs.GPAPUD.bit.GPIO18 = 0;
  GpioCtrlRegs.GPAPUD.bit.GPIO19 = 0;
  GpioCtrlRegs.GPAQSEL2.bit.GPIO19 = 3;
  GpioCtrlRegs.GPAMUX2.bit.GPIO18 = 2;
  GpioCtrlRegs.GPAMUX2.bit.GPIO19 = 2;

  /* 保留原SPI-A管脚连接及输入采样配置。 */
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


    /* NAND数据总线：XD0..XD15依次连接GPIO79..GPIO64。 */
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
    /* 字地址0x220000和0x240000分别选通CLE和ALE。 */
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


/* LD2待机指示；应用状态机决定何时点亮。 */
void Led_SetWait(Uint16 led_on) 
{
  if(led_on != 0U) 
  {
    BOARD_LED_WAIT_SET = 1; 
  }
  else 
  {
    BOARD_LED_WAIT_CLEAR = 1; 
  }
}

/* LD1采集及保存忙指示；不在每个DRDY事件中切换。 */
void CaptureBusy_Set(Uint16 busy) 
{
  if(busy != 0U) 
  {
    BOARD_LED_CAPTURE_SET = 1; 
  }
  else 
  {
    BOARD_LED_CAPTURE_CLEAR = 1; 
  }
}
