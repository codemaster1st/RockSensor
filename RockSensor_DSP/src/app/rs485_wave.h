#ifndef RS485_WAVE_H_
#define RS485_WAVE_H_

#include "DSP28x_Project.h"

/* 前台只切方向到接收，不等待SCI发送完成；调用方须在发送收尾后使用。 */
void AppRs485RxMode(void);
/* 以下文本接口只用于允许应答的前台阶段，会阻塞并逐字节切换收发。
 * 底层有轮询次数上限，整条文本不采用遥测的10 ms总期限。 */
void AppSendStringRs485(const char *msg);
void AppSendCommandFeedback(Uint16 cmd_id);
void AppSendHex32(Uint32 value);

#define APP_TELEMETRY_MAX_BYTES       32U
#define APP_TELEMETRY_MAX_TIMEOUT_MS  10U

/* 前台短遥测发送，len为字节数(1..32)，timeout_ms为整报文ms期限(最多10)。
 * 成功返回1，参数错误或超时返回0；不等ACK、不重试，退出均切回接收。
 * 仅在调度确认安全的窗口调用；依赖Timer0并带有限轮询后备上限。 */
Uint16 AppSendTelemetryRs485(const char *data, Uint16 len, Uint16 timeout_ms);


#endif
