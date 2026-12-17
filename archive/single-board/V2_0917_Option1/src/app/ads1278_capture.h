#ifndef ADS1278_CAPTURE_H_
#define ADS1278_CAPTURE_H_

#include "DSP28x_Project.h"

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

#define ADS1278_SYNC_TIMEOUT_MS        1000UL
#define ADS1278_NO_PROGRESS_TIMEOUT_MS 1000UL
#define ADS1278_WAIT_POLL_LIMIT        100000000UL

#define ADS1278_CAPTURE_STATUS_OK                    0U
#define ADS1278_CAPTURE_STATUS_STOPPED               1U
#define ADS1278_CAPTURE_STATUS_WAIT_LOW_TIMEOUT      2U
#define ADS1278_CAPTURE_STATUS_WAIT_HIGH_TIMEOUT     3U
#define ADS1278_CAPTURE_STATUS_NO_PROGRESS_TIMEOUT   4U

__interrupt void spiRxFifoIsr(void);
void Init_SPI(void);
void ADS1278_OnOff(int FlagOn);
Uint16 StartSampling(void);
void StopSampling(void);
void ServiceSamplingPump(void);
Uint32 AcquireSegmentUntilFullOrStop(void);
Uint16 ADS1278_GetLastCaptureStatus(void);

#endif
