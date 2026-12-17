#ifndef ADS1278_CAPTURE_H_
#define ADS1278_CAPTURE_H_

#include "DSP28x_Project.h"

/* word为16位字；硬件读8通道共12字，当前保留4通道共6字。 */
#define ADS1278_HW_FRAME_WORDS     12UL

#define ADS1278_CHANNEL_GROUP      0U
#if (ADS1278_CHANNEL_GROUP == 0U)
  #define ADS1278_FRAME_START_WORD 0U
#elif (ADS1278_CHANNEL_GROUP == 1U)
  #define ADS1278_FRAME_START_WORD 6U
#else
  #error "ADS1278_CHANNEL_GROUP must be 0 (ch0-3) or 1 (ch4-7)"
#endif

#define ADS1278_FRAME_WORDS        6UL
#define SEG_POINTS                 1000UL
#define SEG_WORDS                  (ADS1278_FRAME_WORDS * SEG_POINTS)
#define ADS1278_CAPTURE_WORDS      SEG_WORDS
#define SEG_BYTES                  (SEG_WORDS * 2UL)

void Init_SPI(void);
#endif
