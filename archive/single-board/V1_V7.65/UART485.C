#include "DSP28x_Project.h"
#include "f2833x_pinmux.h"
#include "nand_MT29F_lld.h"
#include <stdio.h>
#include <string.h>

void scib_echoback_init(void);
void scib_xmit(int a);
void scib_msg(char *msg);
static void scib_wait_tx_done(void);
static void uart_inter_byte_delay(void);
static void scib_set_tx_mode(void);
static void scib_set_rx_mode(void);

typedef unsigned char Uint8;

#define PACKET_LEN 256U
#define UART_INTER_BYTE_DELAY_CYCLES 1000U

#define WAVE_FRAME_MAGIC0 0xA5U
#define WAVE_FRAME_MAGIC1 0x5AU
#define WAVE_FRAME_VERSION 0x01U
#define WAVE_FRAME_TYPE_DATA 0x03U
#define WAVE_CHANNEL_COUNT 4U
#define WAVE_SAMPLE_BYTES 3U
#define WAVE_PAYLOAD_FIXED_LEN 36U
#define WAVE_MAX_SAMPLES_PER_PACKET 16U
/* Storage now keeps only 4 selected channels per frame → 6 words/frame */
#define ADS1278_FRAME_WORDS_LOCAL 6U

static Uint16 uart_crc16_update_byte(Uint16 crc, Uint8 data);
static Uint16 uart_crc16_bytes(const Uint8 *data, Uint16 len);
static void uart_put_u16_be(Uint8 *buf, Uint16 pos, Uint16 value);
static void uart_put_u32_be(Uint8 *buf, Uint16 pos, Uint32 value);
static void uart_put_first4_channels(Uint8 *buf, const Uint16 *frame_words);

Uint8 UART_BUF[PACKET_LEN] = {0};
Uint16 PACKET_CNT = 0xC000U;

void scib_echoback_init(void)
{
  ScibRegs.SCICTL1.bit.SWRESET = 0;
  ScibRegs.SCICCR.all = 0x0007;
  ScibRegs.SCICTL1.all = 0x0003;
  ScibRegs.SCICTL2.all = 0x0000;

#if (CPU_FRQ_150MHZ)
  ScibRegs.SCIHBAUD = 0x0000;
  ScibRegs.SCILBAUD = 0x002F;
#endif
#if (CPU_FRQ_100MHZ)
  ScibRegs.SCIHBAUD = 0x0001;
  ScibRegs.SCILBAUD = 0x0044;
#endif

  ScibRegs.SCIFFTX.all = 0xE040;
  ScibRegs.SCIFFRX.all = 0x2041;
  ScibRegs.SCIFFRX.bit.RXFFOVRCLR = 1;
  ScibRegs.SCIFFCT.all = 0x0000;
  ScibRegs.SCICTL1.all = 0x0023;
}

void scib_xmit(int a)
{
  while(ScibRegs.SCICTL2.bit.TXRDY == 0)
  {
  }
  ScibRegs.SCITXBUF = a;
}

void SEND_DATA_PACKET(const Uint16 *pdata,
                      Uint16 sample_count,
                      Uint32 seg_idx,
                      Uint32 wave_id,
                      Uint32 packet_index,
                      Uint32 packet_count,
                      Uint32 total_words,
                      Uint32 total_points,
                      Uint32 sample_index,
                      Uint16 data_crc)
{
  Uint16 i;
  Uint16 payload_len;
  Uint16 frame_len;
  Uint16 sample_pos;
  Uint16 crc_val;

  if(sample_count > WAVE_MAX_SAMPLES_PER_PACKET)
  {
    sample_count = WAVE_MAX_SAMPLES_PER_PACKET;
  }

  payload_len = (Uint16)(WAVE_PAYLOAD_FIXED_LEN +
                         (sample_count * WAVE_CHANNEL_COUNT * WAVE_SAMPLE_BYTES));
  frame_len = (Uint16)(8U + payload_len + 2U);
  if(frame_len > PACKET_LEN)
  {
    return;
  }

  memset(UART_BUF, 0, sizeof(UART_BUF));

  UART_BUF[0] = WAVE_FRAME_MAGIC0;
  UART_BUF[1] = WAVE_FRAME_MAGIC1;
  UART_BUF[2] = WAVE_FRAME_VERSION;
  UART_BUF[3] = WAVE_FRAME_TYPE_DATA;
  uart_put_u16_be(UART_BUF, 4U, PACKET_CNT);
  uart_put_u16_be(UART_BUF, 6U, payload_len);

  uart_put_u32_be(UART_BUF, 8U, seg_idx);
  uart_put_u32_be(UART_BUF, 12U, wave_id);
  uart_put_u32_be(UART_BUF, 16U, packet_index);
  uart_put_u32_be(UART_BUF, 20U, packet_count);
  uart_put_u32_be(UART_BUF, 24U, total_words);
  uart_put_u32_be(UART_BUF, 28U, total_points);
  uart_put_u32_be(UART_BUF, 32U, sample_index);
  uart_put_u16_be(UART_BUF, 36U, sample_count);
  UART_BUF[38] = WAVE_CHANNEL_COUNT;
  UART_BUF[39] = WAVE_SAMPLE_BYTES;
  uart_put_u16_be(UART_BUF, 40U, data_crc);
  uart_put_u16_be(UART_BUF, 42U, 0U);

  sample_pos = 44U;
  for(i = 0U; i < sample_count; i++)
  {
    uart_put_first4_channels(&UART_BUF[sample_pos],
                             &pdata[(Uint16)(i * ADS1278_FRAME_WORDS_LOCAL)]);
    sample_pos = (Uint16)(sample_pos + (WAVE_CHANNEL_COUNT * WAVE_SAMPLE_BYTES));
  }

  crc_val = uart_crc16_bytes(UART_BUF, (Uint16)(frame_len - 2U));
  uart_put_u16_be(UART_BUF, (Uint16)(frame_len - 2U), crc_val);

  scib_set_tx_mode();
  for(i = 0U; i < frame_len; i++)
  {
    scib_xmit(UART_BUF[i]);
    uart_inter_byte_delay();
  }
  scib_wait_tx_done();
  scib_set_rx_mode();

  if(PACKET_CNT == 0xFFFFU)
  {
    PACKET_CNT = 0xC000U;
  }
  else
  {
    PACKET_CNT++;
  }
}

void scib_msg(char *msg)
{
  int i;

  i = 0;
  scib_set_tx_mode();
  while(msg[i] != '\0')
  {
    scib_xmit(msg[i]);
    i++;
  }
  scib_wait_tx_done();
  scib_set_rx_mode();
}

static void scib_wait_tx_done(void)
{
  while(ScibRegs.SCICTL2.bit.TXEMPTY == 0)
  {
  }
}

static void uart_inter_byte_delay(void)
{
  volatile Uint16 i;

  for(i = 0U; i < UART_INTER_BYTE_DELAY_CYCLES; i++)
  {
    asm(" NOP");
  }
}

static void scib_set_tx_mode(void)
{
  GpioDataRegs.GPCSET.bit.GPIO80 = 1;
}

static void scib_set_rx_mode(void)
{
  GpioDataRegs.GPCCLEAR.bit.GPIO80 = 1;
}

static Uint16 uart_crc16_update_byte(Uint16 crc, Uint8 data)
{
  Uint16 bit_idx;

  crc ^= ((Uint16)data << 8);
  for(bit_idx = 0U; bit_idx < 8U; bit_idx++)
  {
    if((crc & 0x8000U) != 0U)
    {
      crc = (Uint16)((crc << 1) ^ 0x1021U);
    }
    else
    {
      crc <<= 1;
    }
  }

  return crc;
}

static Uint16 uart_crc16_bytes(const Uint8 *data, Uint16 len)
{
  Uint16 crc;
  Uint16 i;

  crc = 0xFFFFU;
  for(i = 0U; i < len; i++)
  {
    crc = uart_crc16_update_byte(crc, data[i]);
  }

  return crc;
}

static void uart_put_u16_be(Uint8 *buf, Uint16 pos, Uint16 value)
{
  buf[pos] = (Uint8)((value >> 8) & 0x00FFU);
  buf[(Uint16)(pos + 1U)] = (Uint8)(value & 0x00FFU);
}

static void uart_put_u32_be(Uint8 *buf, Uint16 pos, Uint32 value)
{
  buf[pos] = (Uint8)((value >> 24) & 0x000000FFUL);
  buf[(Uint16)(pos + 1U)] = (Uint8)((value >> 16) & 0x000000FFUL);
  buf[(Uint16)(pos + 2U)] = (Uint8)((value >> 8) & 0x000000FFUL);
  buf[(Uint16)(pos + 3U)] = (Uint8)(value & 0x000000FFUL);
}

static void uart_put_first4_channels(Uint8 *buf, const Uint16 *frame_words)
{
  buf[0] = (Uint8)((frame_words[0] >> 8) & 0x00FFU);
  buf[1] = (Uint8)(frame_words[0] & 0x00FFU);
  buf[2] = (Uint8)((frame_words[1] >> 8) & 0x00FFU);

  buf[3] = (Uint8)(frame_words[1] & 0x00FFU);
  buf[4] = (Uint8)((frame_words[2] >> 8) & 0x00FFU);
  buf[5] = (Uint8)(frame_words[2] & 0x00FFU);

  buf[6] = (Uint8)((frame_words[3] >> 8) & 0x00FFU);
  buf[7] = (Uint8)(frame_words[3] & 0x00FFU);
  buf[8] = (Uint8)((frame_words[4] >> 8) & 0x00FFU);

  buf[9] = (Uint8)(frame_words[4] & 0x00FFU);
  buf[10] = (Uint8)((frame_words[5] >> 8) & 0x00FFU);
  buf[11] = (Uint8)(frame_words[5] & 0x00FFU);
}
