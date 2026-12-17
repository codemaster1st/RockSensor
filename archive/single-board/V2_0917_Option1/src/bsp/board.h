#ifndef BOARD_H_
#define BOARD_H_

#include "DSP28x_Project.h"

/* Register lvalues keep polling and ISR access free of function-call overhead. */
#define BOARD_LED_CAPTURE_SET    GpioDataRegs.GPASET.bit.GPIO10
#define BOARD_LED_CAPTURE_CLEAR  GpioDataRegs.GPACLEAR.bit.GPIO10
#define BOARD_LED_WAIT_SET       GpioDataRegs.GPASET.bit.GPIO11
#define BOARD_LED_WAIT_CLEAR     GpioDataRegs.GPACLEAR.bit.GPIO11
#define BOARD_ADS1278_DRDY        GpioDataRegs.GPBDAT.bit.GPIO50
#define BOARD_ADS1278_SYNC_SET    GpioDataRegs.GPBSET.bit.GPIO57
#define BOARD_ADS1278_SYNC_CLEAR  GpioDataRegs.GPBCLEAR.bit.GPIO57
#define BOARD_NAND_WP_ASSERT     GpioDataRegs.GPBCLEAR.bit.GPIO51
#define BOARD_NAND_WP_RELEASE    GpioDataRegs.GPBSET.bit.GPIO51
/* U23 /RE + DE: PCB net PWM5A (GPIO8), used as GPIO, not ePWM. */
#define BOARD_RS485_TX            GpioDataRegs.GPASET.bit.GPIO8
#define BOARD_RS485_RX            GpioDataRegs.GPACLEAR.bit.GPIO8

void Board_InitPins(void);
void Board_InitNandBus(void);

#endif
