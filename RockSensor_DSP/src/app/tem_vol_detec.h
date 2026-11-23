#ifndef TEM_VOL_DETEC_H_
#define TEM_VOL_DETEC_H_

#include "DSP28x_Project.h"

#define TEM_VOL_FLAG_VALID       0x0001U
#define TEM_VOL_FLAG_UPDATED     0x0002U
#define TEM_VOL_READ_TIMEOUT_MS  2UL

typedef struct
{
  Uint16 temperature_raw;  /* ADCINA3的12位原码；摄氏温度由配套上位机换算。 */
  Uint16 battery_raw;      /* ADCINA5平均后的12位原码。 */
  Uint16 battery_mv;       /* 二极管后PWR，单位mV；3.0 V标称量程、10k/604欧分压。 */
  Uint16 flags;            /* VALID表示有缓存，UPDATED表示本次成功；非探头接入判据。 */
  Uint32 updated_ms;       /* 最近一次成功整组更新的Timer0毫秒计数。 */
} TemVolSample;

/* 上电前台调用一次；校准ADC并忙等待约5 ms稳定，不新增ADC中断。 */
void TemVol_Init(void);
/* 仅在空闲、完整一段停止采样后保存前，或保存后的安全等待中前台调用。
 * 禁止在活动采样/写NAND/下载时调用。
 * 软件触发A3/A5转换并轮询，Timer0检查2 ms退出阈值，另有有限轮询上限。
 * 成功返回1并整组更新；失败返回0、保留上次值并清UPDATED标志。 */
Uint16 TemVol_Read(void);
/* 返回内部缓存只读指针，不发起转换；下次成功读取会更新其内容。 */
const TemVolSample *TemVol_GetSample(void);

#endif
