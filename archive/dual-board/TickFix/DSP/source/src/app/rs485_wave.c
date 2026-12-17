#include "rs485_wave.h"
#include "../bsp/board.h"

void AppRs485RxMode(void)
{
  BOARD_RS485_RX = 1;
}

void AppRs485TxMode(void)
{
#ifdef ROCK_V3
  BOARD_RS485_TX = 1;
#endif
}

Uint16 AppSendByteRs485(Uint16 data)
{
#ifdef ROCK_V2
  (void)data; return 1U;
#else
  Uint32 timeout;

  AppRs485TxMode();
  DELAY_US(5);

  timeout = 500000UL;
  while((ScibRegs.SCICTL2.bit.TXRDY == 0) && (timeout > 0UL))
  {
    timeout--;
  }

  if(timeout == 0UL)
  {
    AppRs485RxMode();
    return 0U;
  }

  ScibRegs.SCITXBUF = data & 0x00FFU;

  timeout = 500000UL;
  while((ScibRegs.SCICTL2.bit.TXEMPTY == 0) && (timeout > 0UL))
  {
    timeout--;
  }

  DELAY_US(20);
  AppRs485RxMode();

  if(timeout == 0UL)
  {
    return 0U;
  }

  return 1U;
#endif
}

void AppSendStringRs485(const char *msg)
{
  Uint16 i;

  i = 0U;
  while(msg[i] != '\0')
  {
    AppSendByteRs485((Uint16)msg[i]);
    i++;
  }
}

void AppSendBytesRs485(const Uint16 *data, Uint16 len)
{
  Uint16 i;

  for(i = 0U; i < len; i++)
  {
    AppSendByteRs485(data[i]);
  }
}

void AppSendCommandFeedback(Uint16 cmd_id)
{
  static const Uint16 msg_caps[] = {
    0xE6U, 0x94U, 0xB6U, 0xE5U, 0x88U, 0xB0U, 0xE6U, 0x8CU,
    0x87U, 0xE4U, 0xBBU, 0xA4U, 0x20U, 0xE5U, 0xBCU, 0x80U,
    0xE5U, 0xA7U, 0x8BU, 0xE9U, 0x87U, 0x87U, 0xE9U, 0x9BU,
    0x86U, 0x0DU, 0x0AU
  };
  static const Uint16 msg_stop[] = {
    0xE6U, 0x94U, 0xB6U, 0xE5U, 0x88U, 0xB0U, 0xE6U, 0x8CU,
    0x87U, 0xE4U, 0xBBU, 0xA4U, 0x20U, 0xE5U, 0x81U, 0x9CU,
    0xE6U, 0xADU, 0xA2U, 0x0DU, 0x0AU
  };
  static const Uint16 msg_play[] = {
    0xE6U, 0x94U, 0xB6U, 0xE5U, 0x88U, 0xB0U, 0xE6U, 0x8CU,
    0x87U, 0xE4U, 0xBBU, 0xA4U, 0x20U, 0xE5U, 0xBCU, 0x80U,
    0xE5U, 0xA7U, 0x8BU, 0xE5U, 0x9BU, 0x9EU, 0xE6U, 0x94U,
    0xBEU, 0x0DU, 0x0AU
  };
  static const Uint16 msg_clear[] = {
    0xE6U, 0x94U, 0xB6U, 0xE5U, 0x88U, 0xB0U, 0xE6U, 0x8CU,
    0x87U, 0xE4U, 0xBBU, 0xA4U, 0x20U, 0xE6U, 0xB8U, 0x85U,
    0xE7U, 0xA9U, 0xBAU, 0x4EU, 0x41U, 0x4EU, 0x44U, 0x0DU,
    0x0AU
  };
  static const Uint16 msg_stat[] = {
    0xE6U, 0x94U, 0xB6U, 0xE5U, 0x88U, 0xB0U, 0xE6U, 0x8CU,
    0x87U, 0xE4U, 0xBBU, 0xA4U, 0x20U, 0xE6U, 0x9FU, 0xA5U,
    0xE8U, 0xAFU, 0xA2U, 0xE7U, 0x8AU, 0xB6U, 0xE6U, 0x80U,
    0x81U, 0x0DU, 0x0AU
  };
  static const Uint16 msg_pstp[] = {
    0xE6U, 0x94U, 0xB6U, 0xE5U, 0x88U, 0xB0U, 0xE6U, 0x8CU,
    0x87U, 0xE4U, 0xBBU, 0xA4U, 0x20U, 0xE5U, 0x81U, 0x9CU,
    0xE6U, 0xADU, 0xA2U, 0xE5U, 0x9BU, 0x9EU, 0xE6U, 0x94U,
    0xBEU, 0x0DU, 0x0AU
  };

  switch(cmd_id)
  {
  case 0U:
    AppSendBytesRs485(msg_caps, (Uint16)(sizeof(msg_caps) / sizeof(msg_caps[0])));
    break;
  case 1U:
    AppSendBytesRs485(msg_stop, (Uint16)(sizeof(msg_stop) / sizeof(msg_stop[0])));
    break;
  case 2U:
    AppSendBytesRs485(msg_play, (Uint16)(sizeof(msg_play) / sizeof(msg_play[0])));
    break;
  case 3U:
    AppSendBytesRs485(msg_clear, (Uint16)(sizeof(msg_clear) / sizeof(msg_clear[0])));
    break;
  case 4U:
    AppSendBytesRs485(msg_stat, (Uint16)(sizeof(msg_stat) / sizeof(msg_stat[0])));
    break;
  case 5U:
    AppSendBytesRs485(msg_pstp, (Uint16)(sizeof(msg_pstp) / sizeof(msg_pstp[0])));
    break;
  default:
    break;
  }
}

void AppSendHexNibble(Uint16 value)
{
  value &= 0x000FU;
  if(value < 10U)
  {
    AppSendByteRs485((Uint16)('0' + value));
  }
  else
  {
    AppSendByteRs485((Uint16)('A' + value - 10U));
  }
}

void AppSendHex32(Uint32 value)
{
  int shift;

  for(shift = 28; shift >= 0; shift -= 4)
  {
    AppSendHexNibble((Uint16)(value >> shift));
  }
}

/* 整个短报文共用一个截止时间和一份后备轮询预算。 */
static Uint16 TelemetrySendExpired(Uint32 start_ms, Uint16 timeout_ms,
                                   Uint32 *guard)
{
  if(((Uint32)(CpuTimer0.Count - start_ms) >= (Uint32)timeout_ms) ||
     (*guard == 0UL))
  {
    return 1U;
  }
  (*guard)--;
  return 0U;
}

Uint16 AppSendTelemetryRs485(const char *data, Uint16 len, Uint16 timeout_ms)
{
  Uint32 start_ms;
  Uint32 guard;
  Uint16 i;

  if((data == 0) || (len == 0U) ||
     (len > APP_TELEMETRY_MAX_BYTES) || (timeout_ms == 0U))
  {
    AppRs485RxMode();
    return 0U;
  }
  if(timeout_ms > APP_TELEMETRY_MAX_TIMEOUT_MS)
  {
    timeout_ms = APP_TELEMETRY_MAX_TIMEOUT_MS;
  }

  start_ms = CpuTimer0.Count;
  guard = 200000UL;  /* Timer0停止时由有限轮询上限退出；该上限不用于时间标定。 */
  for(i = 0U; i < len; i++)
  {
    if(TelemetrySendExpired(start_ms, timeout_ms, &guard) != 0U)
      goto telemetry_fail;

    AppRs485TxMode();
    DELAY_US(5);
    while(ScibRegs.SCICTL2.bit.TXRDY == 0U)
    {
      if(TelemetrySendExpired(start_ms, timeout_ms, &guard) != 0U)
        goto telemetry_fail;
    }
    if(TelemetrySendExpired(start_ms, timeout_ms, &guard) != 0U)
      goto telemetry_fail;

    ScibRegs.SCITXBUF = (Uint16)data[i] & 0x00FFU;
    while(ScibRegs.SCICTL2.bit.TXEMPTY == 0U)
    {
      if(TelemetrySendExpired(start_ms, timeout_ms, &guard) != 0U)
        goto telemetry_fail;
    }

    DELAY_US(20);
    AppRs485RxMode();
    if(TelemetrySendExpired(start_ms, timeout_ms, &guard) != 0U)
      goto telemetry_fail;
  }
  return 1U;

telemetry_fail:
  AppRs485RxMode();
  return 0U;
}
