/* NAND应用管理。清空仅从非采集/非回放的前台调度进入。 */
#ifndef APP_STORAGE_H_
#define APP_STORAGE_H_

#include "DSP28x_Project.h"

/* 上电前台调用，依赖Timer0中断和已初始化的GPIO；初始化并扫描NAND。
 * 驱动启动最多3次；扫描失败按现配置可持续重试，整体无固定ms期限。 */
void AppStorage_Init(void);
/* 仅IDLE/FULL/ERROR前台处理已登记的清空请求；无请求立即返回。
 * 擦除/坏块检查会阻塞，完成后更新状态并发送成功或失败应答。 */
void ServiceIdleCommands(void);
/* 保存后、扫描后分别调用；有恢复信息才阻塞发送WARN文本。 */
void AppReportSaveRecovery(void);
void AppReportScanRecovery(void);

#endif
