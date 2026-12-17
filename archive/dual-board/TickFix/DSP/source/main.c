/* 整机执行流程：初始化 -> 接收命令 -> 按状态执行待机、采集或下载。
 * 具体采样、NAND、串口和温压实现分别位于对应模块。 */
#include "src/app/app.h"
#include "src/app/app_state.h"
#include "src/app/app_command.h"
#include "src/app/app_capture.h"
#include "src/app/app_storage.h"
#include "src/app/app_telemetry.h"
#include "src/bsp/board.h"
#include "src/bsp/board_time.h"

void main(void)
{
  /* 按以下顺序启动一次；寄存器设置和各功能实现留在对应模块。 */
  App_InitSystem();       /* 软件状态、系统时钟、RAM函数和Flash。 */
  App_InitPeripherals();  /* 管脚、串口、SPI、Timer0及PIE初始配置。 */
  App_EnableInterrupts(); /* 安装中断向量并开放中断，之后毫秒计数才能推进。 */
  DualInit();
#ifdef ROCK_V3
  AppTelemetry_Init();
#endif
  AppStorage_Init();      /* NAND初始化、几何检查及已有记录扫描。 */

  while(1)
  {
#ifdef ROCK_V2
    /* Poll U31 continuously, never parse the PC port or drive SYNC. */
    DualPoll();
#else
    /* 先接收当前状态允许的命令，再补发已离开活动采样阶段的STOP应答。 */
    ServiceCommandRx();
    ServiceDeferredStopFeedback();

    /* LD2表示待机；LD1由采集和保存模块控制。 */
    Led_SetWait((g_app_state == APP_STATE_IDLE) ? 1U : 0U);

    switch(g_app_state)
    {
    case APP_STATE_IDLE:
    case APP_STATE_FULL:
    case APP_STATE_ERROR:
      /* 非采集/下载状态：处理已登记的维护请求，按原条件更新温压。 */
      ServiceIdleCommands();
      ServiceTemVol(0U, 0UL, 0UL);
      Delay_nMS(1U);
      break;

    case APP_STATE_CAPTURING:
      /* 一段1000点 -> NAND保存 -> 原有等待窗口，温压只在安全窗口处理。
       * 本接口会阻塞；内部继续接收允许的停止请求。 */
      DualCaptureService();
      break;

    case APP_STATE_PLAYING:
      /* 连续下载，整段后留20 ms停止窗口；退出后恢复接收和温压调度。 */
      if(g_dual_play) DualPlayback();
      else ServicePlaybackAndResumeTelemetry();
      break;

    default:
      /* 非法状态沿用原兜底：转为错误态，下一轮处理允许的命令。 */
      g_app_state = APP_STATE_ERROR;
      break;
    }
#endif
  }
}
