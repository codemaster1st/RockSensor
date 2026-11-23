/* 旧ASCII命令接口。复用同一个解析器，不从中断中调用。 */
#ifndef APP_COMMAND_H_
#define APP_COMMAND_H_

/* 上电状态初始化；在开始接收命令前调用一次。 */
void AppCommand_Reset(void);
/* 前台每次最多读取32字节；解析出的命令可能同步应答或执行健康扫描。
 * 采集会话仅接受STOP，下载仅接受STOP/PSTP；非固定耗时接口。 */
void ServiceCommandRx(void);
/* FlagSampling为0后取出并清待应答标志，再补发STOP应答。
 * 包含阻塞文本发送；只在前台调用，不能移入SPI接收中断。 */
void ServiceDeferredStopFeedback(void);

#endif
