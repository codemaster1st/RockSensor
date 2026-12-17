#include "nand_hw_if.h"
#include "DSP2833x_Device.h"     // Headerfile Include File
#include "DSP2833x_Examples.h"   // Examples Include File
#include "src/bsp/board.h"

void PLATFORM_Init(void)
{
	Board_InitNandBus();
}

/**
 	Open NAND device.
 	This function is called every time an I/O is performed.
*/
void PLATFORM_Open(void)
{
	PLATFORM_UnsetWriteProtect();
	return;
}

/**
	NAND Command input.
	This function is used to send a command to NAND.
*/
void PLATFORM_SendCmd(bus_t ubCommand)
{
	*(NAND_Cmd) = ubCommand;
}

/**
	NAND Address input.
	This function is used to send an address to NAND.
*/
void PLATFORM_SendAddr(bus_t ubAddress)
{
	*(NAND_Addr) = ubAddress;
}

/**
	NAND Data input.
	This function is used to send data to NAND.
*/
void PLATFORM_SendData(bus_t data)
{
	*(NAND_Data) = data;
}

/**
	NAND Data output.
	This function is used to read data from NAND.
*/
bus_t PLATFORM_ReadData(void)
{
	return (bus_t)(*(NAND_Data)&0x00ff);
}

/**
	NAND Write protect (set WP = L).
	This function is used to set Write Protect (WP) pin to LOW
*/
void PLATFORM_SetWriteProtect(void)
{
	BOARD_NAND_WP_ASSERT = 1;
	return;
}

/**
	NAND Write protect (set WP = H).
	This function is used to set Write Protect (WP) pin to HIGH
*/
void PLATFORM_UnsetWriteProtect(void)
{
	BOARD_NAND_WP_RELEASE = 1;
	return;
}

/**
	Wait for microseconds.
	This function should call a platform or OS wait() function.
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
	Close HW NAND Controller.
	This function is used to close the NAND HW controller in the right way.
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
