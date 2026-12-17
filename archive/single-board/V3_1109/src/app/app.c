/* 整机初始化与下载收尾；主循环状态分发见main.c。
 * 这里协调模块，不包含命令逐字节解析、页写入或ADC换算实现。 */
#include "app.h"
#include "app_state.h"
#include "app_command.h"
#include "app_telemetry.h"
#include "ads1278_capture.h"
#include "playback.h"
#include "rs485_wave.h"
#include "../bsp/board.h"
#include "../bsp/board_time.h"

extern void scib_echoback_init(void);
extern Uint16 RamfuncsLoadStart;
extern Uint16 RamfuncsLoadEnd;
extern Uint16 RamfuncsRunStart;


void ServicePlaybackAndResumeTelemetry(void)
{
  ServicePlaybackState();
  if(g_app_state == APP_STATE_PLAYING) return;

  /* 回放退出后先恢复接收，再清本次停止标志，让温压重新获得调度机会。 */
  AppRs485RxMode();
  g_stop_request = 0U;
  g_stop_after_pair = 0U;
  AppTelemetry_MakeDue();
}

/* 启动阶段1：软件状态、系统时钟和RAM函数；main中明确展示后续顺序。 */
void App_InitSystem(void)
{
  /* 1. 启动期复位软件状态；运行中不要重调此函数清采集缓冲。 */
  AppState_Reset();
  AppCommand_Reset();
  /* 2. 沿用已验证的时钟、RAM函数和Flash初始化顺序。 */
  InitSysCtrl(); 
  DINT; 
  IER = 0x0000; 
  IFR = 0x0000; 
  MemCopy(&RamfuncsLoadStart, &RamfuncsLoadEnd, &RamfuncsRunStart); 
  InitFlash(); 
}

/* 启动阶段2：在全局中断关闭时初始化管脚、外设和PIE。 */
void App_InitPeripherals(void)
{
  Board_InitPins();
  scib_echoback_init(); 

  InitPieCtrl(); 
  InitPieVectTable(); 

  Init_SPI(); 
  Init_Timer0(); 
}

/* 启动阶段3：外设就绪后安装向量并开放中断；温压/NAND初始化随后执行。 */
void App_EnableInterrupts(void)
{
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

}
