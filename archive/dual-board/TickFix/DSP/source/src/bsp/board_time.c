/* 板级时间基准：沿用Timer0的1 ms中断，不新增定时器或中断。 */
#include "board_time.h"

/* 忙等待期间依靠Timer0中断推进计数；不能在关中断时调用。 */
void Delay_nMS(unsigned int n) 
{
  Uint32 temp; 
  temp  = CpuTimer0.Count; 
  while((Uint32)(CpuTimer0.Count - temp) < (Uint32)n); 
}

/* 只维护毫秒计数并应答PIE，保持中断处理简短。 */
#pragma CODE_SECTION(cpu_timer0_isr, ".TI.ramfunc")
__interrupt void cpu_timer0_isr(void)
{
  CpuTimer0.Count++; 
  PieCtrlRegs.PIEACK.all = PIEACK_GROUP1; 
}

/* 90 MHz CPU时钟配置下产生1 ms节拍，保持原参数和启动顺序。 */
void Init_Timer0(void) 
{
  InitCpuTimers();
  CpuTimer0.Count = 0UL;  /* Set the epoch before Timer0 is started. */ 
  ConfigCpuTimer(&CpuTimer0, 90.0, 1000.0); 
  CpuTimer0Regs.TCR.all = 0x4000; 
  IER |= M_INT1; 
  PieCtrlRegs.PIEIER1.bit.INTx7 = 1; 
  StartCpuTimer0(); 
}
