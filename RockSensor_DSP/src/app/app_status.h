/* 应用状态输出。业务模块决定何时允许发送，底层驱动不拼STAT正文。 */
#ifndef APP_STATUS_H_
#define APP_STATUS_H_

/* 前台长文本输出，会阻塞；调用方须避开活动采集与下载波形发送阶段。 */
void AppSendStatus(void);
/* 原驱动初始化/恢复入口；当前恢复配置下点亮待机灯后返回。
 * 关闭RUNTIME_RECOVER_ENABLE后会停机，不是通用失败码记录函数。 */
void error(void);

#endif
