/* 状态正文与标准输出入口。仅在允许的前台阶段发送长文本。 */
#include "app_status.h"
#include "app_config.h"
#include "app_state.h"
#include "nand_log.h"
#include "rs485_wave.h"
#include "../bsp/board.h"
#include <stdio.h>

static const char *AppStateName(void) 
{
  switch(g_app_state) 
  {
  case APP_STATE_IDLE: 
    return "IDLE"; 
  case APP_STATE_CAPTURING: 
    return "CAPTURING"; 
  case APP_STATE_PLAYING: 
    return "PLAYING"; 
  case APP_STATE_FULL: 
    return "FULL"; 
  case APP_STATE_ERROR: 
    return "ERROR"; 
  default: 
    return "UNKNOWN"; 
  }
}

/* STAT字段和输出次序保持旧协议；采集期间由命令模块拦截。 */
void AppSendStatus(void) 
{
  Uint32 max_segments; 
  nand_addr_t addr; 

  max_segments = Log_MaxSegments(); 
  AppSendStringRs485("STAT S="); 
  AppSendStringRs485(AppStateName()); 
  AppSendStringRs485(" WAVES=0x"); 
  AppSendHex32(g_wave_count); 
  AppSendStringRs485(" NEXT=0x"); 
  AppSendHex32(g_next_seg_idx); 
  AppSendStringRs485(" MAX=0x"); 
  AppSendHex32(max_segments); 
  AppSendStringRs485(" GEOM=0x"); 
  AppSendHex32((Uint32)g_log_geometry_ok); 
  if((g_next_seg_idx < max_segments) && 
     (Log_GetSegAddr(g_next_seg_idx, 0U, &addr) != 0U)) 
  {
    AppSendStringRs485(" LUN=0x"); 
    AppSendHex32(addr.lun); 
    AppSendStringRs485(" BLOCK=0x"); 
    AppSendHex32(addr.block); 
    AppSendStringRs485(" PAGE=0x"); 
    AppSendHex32(addr.page); 
  }
  else 
  {
    AppSendStringRs485(" LUN=0xFFFFFFFF BLOCK=0xFFFFFFFF PAGE=0xFFFFFFFF"); 
  }
  AppSendStringRs485(" POINTS=0x");
  AppSendHex32(SEG_POINTS);
  AppSendStringRs485(" WAIT_MS=0x");
  AppSendHex32(g_capture_wait_ms);
  AppSendStringRs485(" FAIL=0x"); 
  AppSendHex32((Uint32)g_fail_code); 
  AppSendStringRs485("\r\n"); 
}

/* 保留原驱动回退入口，失败记录由app_state统一保存。 */
void error(void) 
{
#if RUNTIME_RECOVER_ENABLE 
  Led_SetWait(1U); 
  return; 
#else 
  __asm("     ESTOP0"); 
  for (;;) 
    ; 
#endif 
}

/* printf默认不走SCI-B，防止调试输出挤占采样和半双工窗口。 */
int fputc(int ch, FILE *f) 
{
  f = f; 
#if SCIB_TEXT_OUTPUT_ENABLE 
  while(ScibRegs.SCICTL2.bit.TXRDY == 0); 
  ScibRegs.SCITXBUF=ch; 
#else 
  ch = ch; 
#endif 
  return ch; 
}
