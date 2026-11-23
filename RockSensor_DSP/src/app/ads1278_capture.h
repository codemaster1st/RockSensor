#ifndef ADS1278_CAPTURE_H_
#define ADS1278_CAPTURE_H_

#include "DSP28x_Project.h"

/* word为16位字；硬件读8通道共12字，当前保留4通道共6字。 */
#define ADS1278_HW_FRAME_WORDS     12UL

#define ADS1278_CHANNEL_GROUP      0U
#if (ADS1278_CHANNEL_GROUP == 0U)
  #define ADS1278_FRAME_START_WORD 0U
#elif (ADS1278_CHANNEL_GROUP == 1U)
  #define ADS1278_FRAME_START_WORD 6U
#else
  #error "ADS1278_CHANNEL_GROUP must be 0 (ch0-3) or 1 (ch4-7)"
#endif

#define ADS1278_FRAME_WORDS        6UL
#define SEG_POINTS                 1000UL
#define SEG_WORDS                  (ADS1278_FRAME_WORDS * SEG_POINTS)
#define ADS1278_CAPTURE_WORDS      SEG_WORDS
#define SEG_BYTES                  (SEG_WORDS * 2UL)

#define ADS1278_SYNC_TIMEOUT_MS        1000UL
#define ADS1278_NO_PROGRESS_TIMEOUT_MS 1000UL
#define ADS1278_WAIT_POLL_LIMIT        100000000UL

#define ADS1278_CAPTURE_STATUS_OK                    0U
#define ADS1278_CAPTURE_STATUS_STOPPED               1U
#define ADS1278_CAPTURE_STATUS_WAIT_LOW_TIMEOUT      2U
#define ADS1278_CAPTURE_STATUS_WAIT_HIGH_TIMEOUT     3U
#define ADS1278_CAPTURE_STATUS_NO_PROGRESS_TIMEOUT   4U

/* 仅由SPI接收中断进入：取FIFO、丢弃首帧并发布缓存进度；不做耗时业务。 */
__interrupt void spiRxFifoIsr(void);
/* 上电前台配置SPI；中断向量与CPU/PIE使能由整机初始化设置。 */
void Init_SPI(void);
/* 仅设置ADS1278的SYNC电平，ON为高、其余为低；不切断芯片供电。 */
void ADS1278_OnOff(int FlagOn);
/* 前台清缓存进度并等待DRDY同步，成功返回1、失败返回0；会阻塞。
 * 成功后允许SPI接收中断，下一帧由ServiceSamplingPump启动。 */
Uint16 StartSampling(void);
/* 前台撤销采样权限并屏蔽SPI接收中断；不等待正在移位的一帧完成。 */
void StopSampling(void);
/* 活动采样前台热路径：轮询DRDY低电平，单次填12字启动SPI后立即返回。
 * 数据由spiRxFifoIsr搬入RAM，禁止在此加入ADC、NAND或长串口操作。 */
void ServiceSamplingPump(void);
/* 前台阻塞至一段采满、STOP或无进度超时；内部继续轮询允许的命令。
 * 返回已接收的16位字数，须结合下方状态接口判断，不能直接当作点数。 */
Uint32 AcquireSegmentUntilFullOrStop(void);
/* 读取最近采集状态，无硬件等待；返回上方ADS1278_CAPTURE_STATUS_*。 */
Uint16 ADS1278_GetLastCaptureStatus(void);

#endif
