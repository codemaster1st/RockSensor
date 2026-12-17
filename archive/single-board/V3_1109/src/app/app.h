/* 启动阶段与下载收尾；初始化顺序和状态分发直接在main.c展示。 */
#ifndef APP_H_
#define APP_H_

#include "DSP28x_Project.h"

/* 以下3阶段在上电前台按声明顺序各调用一次，不得在运行中重新初始化。 */
/* 清软件状态，初始化系统时钟、RAM函数和Flash；随后保持全局中断关闭。 */
void App_InitSystem(void);
/* 依赖系统阶段完成；配置管脚、SCI/SPI/Timer0及PIE，不开放全局中断。 */
void App_InitPeripherals(void);
/* 依赖外设阶段完成；安装向量并开放中断，然后才能初始化温压与NAND。
 * 声纹SPI接收中断仍待StartSampling按采集边界启用。 */
void App_EnableInterrupts(void);
/* 仅PLAYING前台调用；下载期间会阻塞，段间接收允许的停止命令。
 * 若已退出PLAYING，先恢复接收、清停止请求，再让温压获得更新机会。 */
void ServicePlaybackAndResumeTelemetry(void);

#endif
