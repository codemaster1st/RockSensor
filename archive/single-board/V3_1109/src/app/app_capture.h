/* 应用采集协调。ServiceCaptureState可能阻塞到一段完成；不是周期中断任务。 */
#ifndef APP_CAPTURE_H_
#define APP_CAPTURE_H_

#include "DSP28x_Project.h"

/* 采集启动前台调用，等待DRDY先低后高；返回ADS1278_CAPTURE_STATUS_*，
 * OK为0。每个电平阶段有1000 ms阈值及轮询上限，期间接收STOP。 */
Uint16 EnsureAds1278StreamRunning(void);
/* 采样已停止、所需成对提交已处理后调用；清停止请求、回到IDLE并发送应答。
 * 本接口包含阻塞串口输出，不负责等待/终止尚在运行的SPI传输。 */
void CompleteCaptureStop(void);
/* 仅CAPTURING前台调用：采一段、保存、执行原等待窗口；会阻塞。
 * 温压只在保存后的安全窗口调度；失败状态与原因通过共享状态记录。 */
void ServiceCaptureState(void);

#endif
