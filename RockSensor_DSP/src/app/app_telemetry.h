/* 温压调度接口；仅在前台调用，驱动及采样值仍由tem_vol_detec负责。 */
#ifndef APP_TELEMETRY_H_
#define APP_TELEMETRY_H_

#include "DSP28x_Project.h"

/* 上电前台调用一次；包含内部ADC校准与约5 ms稳定等待。 */
void AppTelemetry_Init(void);
/* 下载收尾时仅调整到期时间，不立即读取或发送；后续仍检查安全条件。 */
void AppTelemetry_MakeDue(void);
/* 前台调用。in_wait=0用于IDLE/FULL/ERROR，其余两参数传0；
 * in_wait非0仅用于采集保存后等待，wait_start为Timer0起点、wait_ms为ms。
 * 约每秒到期一次；窗口前10 ms内且满足2+10+10 ms预算才启动。
 * 读取与短报文上传会占用前台，计入原等待；采样/下载/停止请求时跳过。 */
void ServiceTemVol(Uint16 in_wait, Uint32 wait_start, Uint32 wait_ms);

#endif
