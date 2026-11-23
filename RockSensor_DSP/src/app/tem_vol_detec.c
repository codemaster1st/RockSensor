#include "tem_vol_detec.h"

/* Timer0停止时由轮询上限退出；此上限不是经标定的延时时间。 */
#define TEM_VOL_POLL_LIMIT  10000UL

static TemVolSample s_sample;
static Uint16 s_initialized = 0U;

void TemVol_Init(void)
{
  if(s_initialized != 0U) return;

  EALLOW;
  SysCtrlRegs.PCLKCR0.bit.ADCENCLK = 1U;
  ADC_cal();
  EDIS;

  /* 保留ADC_cal设置的ADCREFSEL和ADCOFFTRIM，不改变系统时钟。 */
  AdcRegs.ADCTRL1.all = 0U;
  AdcRegs.ADCTRL1.bit.SEQ_CASC = 1U;
  AdcRegs.ADCTRL1.bit.ACQ_PS = 15U;
  AdcRegs.ADCTRL1.bit.CPS = 0U;
  AdcRegs.ADCTRL2.all = 0U;  /* 仅使用软件SOC触发转换，不启用ADC中断。 */
  AdcRegs.ADCTRL3.all = 0x00E4U;
  /* HSPCLK 45 MHz / (2 * ADCCLKPS=2) / (CPS+1) = 11.25 MHz. */
  AdcRegs.ADCMAXCONV.all = 9U;
  /* 先转换A3五次，再转换A5五次；每组均丢弃首个结果。 */
  AdcRegs.ADCCHSELSEQ1.all = 0x3333U;
  AdcRegs.ADCCHSELSEQ2.all = 0x5553U;
  AdcRegs.ADCCHSELSEQ3.all = 0x0055U;
  AdcRegs.ADCCHSELSEQ4.all = 0U;
  AdcRegs.ADCTRL2.bit.RST_SEQ1 = 1U;
  AdcRegs.ADCST.bit.INT_SEQ1_CLR = 1U;
  DELAY_US(5000L);

  s_sample.temperature_raw = 0U;
  s_sample.battery_raw = 0U;
  s_sample.battery_mv = 0U;
  s_sample.flags = 0U;
  s_sample.updated_ms = 0UL;
  s_initialized = 1U;
}

Uint16 TemVol_Read(void)
{
  Uint32 start_ms;
  Uint32 guard;
  Uint32 temperature_sum;
  Uint32 battery_sum;
  Uint16 temperature_raw;
  Uint16 battery_raw;

  s_sample.flags &= TEM_VOL_FLAG_VALID;
  if(s_initialized == 0U) return 0U;

  start_ms = CpuTimer0.Count;
  guard = TEM_VOL_POLL_LIMIT;
  AdcRegs.ADCTRL2.bit.RST_SEQ1 = 1U;
  AdcRegs.ADCST.bit.INT_SEQ1_CLR = 1U;
  AdcRegs.ADCTRL2.bit.SOC_SEQ1 = 1U;

  while(AdcRegs.ADCST.bit.INT_SEQ1 == 0U)
  {
    if(((Uint32)(CpuTimer0.Count - start_ms) >= TEM_VOL_READ_TIMEOUT_MS) ||
       (guard == 0UL))
    {
      AdcRegs.ADCTRL2.bit.RST_SEQ1 = 1U;
      AdcRegs.ADCST.bit.INT_SEQ1_CLR = 1U;
      return 0U;
    }
    guard--;
  }

  /* 外设结果寄存器采用左对齐格式，累加前先右移对齐。 */
  temperature_sum = (Uint32)(AdcRegs.ADCRESULT1 >> 4) +
                    (Uint32)(AdcRegs.ADCRESULT2 >> 4) +
                    (Uint32)(AdcRegs.ADCRESULT3 >> 4) +
                    (Uint32)(AdcRegs.ADCRESULT4 >> 4);
  battery_sum = (Uint32)(AdcRegs.ADCRESULT6 >> 4) +
                (Uint32)(AdcRegs.ADCRESULT7 >> 4) +
                (Uint32)(AdcRegs.ADCRESULT8 >> 4) +
                (Uint32)(AdcRegs.ADCRESULT9 >> 4);
  AdcRegs.ADCTRL2.bit.RST_SEQ1 = 1U;
  AdcRegs.ADCST.bit.INT_SEQ1_CLR = 1U;

  if((Uint32)(CpuTimer0.Count - start_ms) >= TEM_VOL_READ_TIMEOUT_MS) return 0U;

  temperature_raw = (Uint16)((temperature_sum + 2UL) >> 2);
  battery_raw = (Uint16)((battery_sum + 2UL) >> 2);
  s_sample.temperature_raw = temperature_raw;
  s_sample.battery_raw = battery_raw;
  /* 测点为D14/D15后的PWR：R303=10kΩ，R304=604Ω（标记76A）。
   * 3,000 mV * (10,000 + 604) / 604 = 52,668.874 mV，下方取整使用。
   * 不叠加二极管压降或温度补偿。 */
  s_sample.battery_mv = (Uint16)(((Uint32)battery_raw * 52669UL + 2048UL) >> 12);
  s_sample.updated_ms = CpuTimer0.Count;
  s_sample.flags = TEM_VOL_FLAG_VALID | TEM_VOL_FLAG_UPDATED;
  return 1U;
}

const TemVolSample *TemVol_GetSample(void)
{
  return &s_sample;
}
