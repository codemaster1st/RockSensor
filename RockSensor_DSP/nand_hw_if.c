#include "nand_hw_if.h"
#include "DSP2833x_Device.h"     // 器件寄存器定义头文件
#include "DSP2833x_Examples.h"   // 器件支持接口头文件
#include "src/bsp/board.h"

void PLATFORM_Init(void)
{
	Board_InitNandBus();
}

/**
 	打开NAND设备。
 	每次I/O操作时调用本接口。
*/
void PLATFORM_Open(void)
{
	PLATFORM_UnsetWriteProtect();
	return;
}

/**
	NAND命令输入。
	向NAND发送命令。
*/
void PLATFORM_SendCmd(bus_t ubCommand)
{
	*(NAND_Cmd) = ubCommand;
}

/**
	NAND地址输入。
	向NAND发送地址。
*/
void PLATFORM_SendAddr(bus_t ubAddress)
{
	*(NAND_Addr) = ubAddress;
}

/**
	NAND数据输入。
	向NAND写入数据。
*/
void PLATFORM_SendData(bus_t data)
{
	*(NAND_Data) = data;
}

/**
	NAND数据输出。
	从NAND读取数据。
*/
bus_t PLATFORM_ReadData(void)
{
	return (bus_t)(*(NAND_Data)&0x00ff);
}

/**
	启用NAND写保护（WP置低）。
	将写保护管脚WP置为低电平。
*/
void PLATFORM_SetWriteProtect(void)
{
	BOARD_NAND_WP_ASSERT = 1;
	return;
}

/**
	解除NAND写保护（WP置高）。
	将写保护管脚WP置为高电平。
*/
void PLATFORM_UnsetWriteProtect(void)
{
	BOARD_NAND_WP_RELEASE = 1;
	return;
}

/**
	平台延时接口。
	按NanoSeconds参数执行现有空循环。
*/
void PLATFORM_Wait(unsigned int NanoSeconds)
{
	unsigned int i;
	for(i=0;i<NanoSeconds/5;i++);  //11.111ns*NanoSeconds/10
	/*
	unsigned int StartTime;
	StartTime = CpuTimer0.Count;
	while((CpuTimer0.Count - StartTime) < microseconds); */
}

/**
	关闭NAND硬件控制器。
	此接口用于按平台要求结束NAND硬件操作。
*/
void PLATFORM_Close(void)
{
	return;
}

unsigned int clock(void)
{
    return CpuTimer0.Count;
}

MT_uint32 PLATFORM_GetTickMs(void)
{
    return (MT_uint32)CpuTimer0.Count;
}
