#ifndef BOARD_H_
#define BOARD_H_

#include "DSP28x_Project.h"

/* 通过寄存器左值直接访问，避免轮询和ISR路径增加函数调用开销。 */
#define BOARD_LED_CAPTURE_SET    GpioDataRegs.GPASET.bit.GPIO10
#define BOARD_LED_CAPTURE_CLEAR  GpioDataRegs.GPACLEAR.bit.GPIO10
#define BOARD_LED_WAIT_SET       GpioDataRegs.GPASET.bit.GPIO11
#define BOARD_LED_WAIT_CLEAR     GpioDataRegs.GPACLEAR.bit.GPIO11
#define BOARD_ADS1278_DRDY        GpioDataRegs.GPBDAT.bit.GPIO50
#define BOARD_ADS1278_SYNC_SET    GpioDataRegs.GPBSET.bit.GPIO57
#define BOARD_ADS1278_SYNC_CLEAR  GpioDataRegs.GPBCLEAR.bit.GPIO57
#define BOARD_NAND_WP_ASSERT     GpioDataRegs.GPBCLEAR.bit.GPIO51
#define BOARD_NAND_WP_RELEASE    GpioDataRegs.GPBSET.bit.GPIO51
/* U23的/RE与DE共用PCB的PWM5A网络（GPIO8），按普通GPIO控制。 */
#define BOARD_RS485_TX            GpioDataRegs.GPASET.bit.GPIO8
#define BOARD_RS485_RX            GpioDataRegs.GPACLEAR.bit.GPIO8

/* 上电前台配置控制GPIO和SCI/SPI复用，并设定初始电平；不含业务等待。 */
void Board_InitPins(void);
/* NAND驱动PLATFORM_Init调用，配置XINTF时钟/总线与NAND复用；不读写日志。 */
void Board_InitNandBus(void);

/* 前台立即设置LED，无延时；传入非0点亮、0熄灭。
 * LD2由状态调度显示IDLE，LD1由采集/保存边界控制，等待窗口熄灭。 */
void Led_SetWait(Uint16 led_on);
void CaptureBusy_Set(Uint16 busy);

#endif
