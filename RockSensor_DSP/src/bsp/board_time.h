#ifndef BOARD_TIME_H_
#define BOARD_TIME_H_

#include "DSP28x_Project.h"

/* 上电前台配置并启动Timer0；沿用90 MHz CPU、1000 us中断周期。
 * 初始化后还需由应用挂接中断向量并允许中断；此时计数才会推进。 */
void Init_Timer0(void);
/* 仅由Timer0中断调用，递增CpuTimer0.Count并应答PIE。 */
__interrupt void cpu_timer0_isr(void);

/* 前台忙等待n毫秒，CPU持续轮询；依赖Timer0中断推进，无独立超时。
 * 关中断或ISR内不可调用；等待期间本函数不主动解析命令/运行其他任务。 */
void Delay_nMS(unsigned int n);

#endif
