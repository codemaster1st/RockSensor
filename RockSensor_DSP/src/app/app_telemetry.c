/* 温压低速任务：空闲或保存后的原等待窗口调用，采样/下载忙时退出。
 * 读取和上传计入原间隔，保留2/10/10 ms预算，不增加STAT轮询。 */
#include "app_telemetry.h"
#include "app_config.h"
#include "app_state.h"
#include "app_command.h"
#include "tem_vol_detec.h"
#include "rs485_wave.h"

static Uint32 g_tem_vol_last_attempt_ms;

void AppTelemetry_Init(void)
{
  TemVol_Init();
  g_tem_vol_last_attempt_ms = CpuTimer0.Count;
}

/* 下载收尾后让下一次前台服务立即有机会更新，仍经过全部安全条件。 */
void AppTelemetry_MakeDue(void)
{
  g_tem_vol_last_attempt_ms = CpuTimer0.Count - TEM_VOL_PERIOD_MS;
}


static Uint16 TemVolWindowHasBudget(Uint32 start, Uint32 duration,
                                    Uint32 required)
{
  Uint32 elapsed = (Uint32)(CpuTimer0.Count - start);
  return ((elapsed < duration) && (required <= duration - elapsed));
}

static Uint16 TemVolAppendText(char *packet, Uint16 pos, const char *text)
{
  while(*text != '\0') packet[pos++] = *text++;
  return pos;
}

static Uint16 TemVolAppendNumber(char *packet, Uint16 pos, Uint16 value)
{
  char digits[5];
  Uint16 count = 0U;
  do {
    digits[count++] = (char)('0' + (value % 10U));
    value /= 10U;
  } while(value != 0U);
  while(count != 0U) packet[pos++] = digits[--count];
  return pos;
}

void ServiceTemVol(Uint16 in_wait, Uint32 wait_start, Uint32 wait_ms)
{
  const TemVolSample *sample;
  char packet[32];
  Uint16 used;
  Uint16 flags;

  if((FlagSampling != 0) || (g_stop_request != 0U) ||
     (g_stop_after_pair != 0U) || (g_clear_request != 0U)) return;
  if(in_wait != 0U)
  {
    if((g_app_state != APP_STATE_CAPTURING) ||
       ((Uint32)(CpuTimer0.Count - wait_start) > 10UL) ||
       (TemVolWindowHasBudget(wait_start, wait_ms,
          TEM_VOL_READ_BUDGET_MS + TEM_VOL_SEND_BUDGET_MS +
          TEM_VOL_TAIL_GUARD_MS) == 0U)) return;
  }
  else if((g_app_state != APP_STATE_IDLE) &&
          (g_app_state != APP_STATE_FULL) &&
          (g_app_state != APP_STATE_ERROR)) return;

  if((Uint32)(CpuTimer0.Count - g_tem_vol_last_attempt_ms) <
     TEM_VOL_PERIOD_MS) return;
  g_tem_vol_last_attempt_ms = CpuTimer0.Count;
  (void)TemVol_Read();

  /* 开始半双工短报文上传前，再处理一次接收命令，保留STOP响应机会。 */
  ServiceCommandRx();
  ServiceDeferredStopFeedback();
  if((g_stop_request != 0U) || (g_stop_after_pair != 0U) ||
     (g_clear_request != 0U) || (FlagSampling != 0)) return;
  if(in_wait != 0U)
  {
    if((g_app_state != APP_STATE_CAPTURING) ||
       (TemVolWindowHasBudget(wait_start, wait_ms,
           TEM_VOL_SEND_BUDGET_MS + TEM_VOL_TAIL_GUARD_MS) == 0U)) return;
  }
  else if((g_app_state != APP_STATE_IDLE) &&
          (g_app_state != APP_STATE_FULL) &&
          (g_app_state != APP_STATE_ERROR)) return;

  sample = TemVol_GetSample();
  used = TemVolAppendText(packet, 0U, "TV V=");
  used = TemVolAppendNumber(packet, used, sample->battery_mv);
  used = TemVolAppendText(packet, used, " T=");
  used = TemVolAppendNumber(packet, used, sample->temperature_raw);
  used = TemVolAppendText(packet, used, " F=");
  flags = sample->flags & 3U;
  packet[used++] = '0';
  packet[used++] = (char)('0' + flags);
  packet[used++] = '\r';
  packet[used++] = '\n';
  (void)AppSendTelemetryRs485(packet, used, TEM_VOL_SEND_BUDGET_MS);
}
