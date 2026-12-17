
#include "nand_hw_if.h"

void PLATFORM_Init()
{


}

/**
 	Open NAND device.
 	This function is called every time an I/O is performed.
*/
void PLATFORM_Open(void)
{


}

/**
	NAND Command input.
	This function is used to send a command to NAND.
*/
void PLATFORM_SendCmd(bus_t ubCommand)
{


}

/**
	NAND Address input.
	This function is used to send an address to NAND.
*/
void PLATFORM_SendAddr(bus_t ubAddress)
{

}

/**
	NAND Data input.
	This function is used to send data to NAND.
*/
void PLATFORM_SendData(bus_t data)
{

}

/**
	NAND Data output.
	This function is used to read data from NAND.
*/
bus_t PLATFORM_ReadData(void)
{

}

/**
	NAND Write protect (set WP = L).
	This function is used to set Write Protect (WP) pin to LOW
*/
void PLATFORM_SetWriteProtect(void)
{

}

/**
	NAND Write protect (set WP = H).
	This function is used to set Write Protect (WP) pin to HIGH
*/
void PLATFORM_UnsetWriteProtect(void)
{

}

/**
	Wait for microseconds.
	This function should call a platform or OS wait() function.
*/
void PLATFORM_Wait(int microseconds)
{

}

/**
	Close HW NAND Controller.
	This function is used to close the NAND HW controller in the right way.
*/
void PLATFORM_Close(void)
{

}

unsigned int clock(void)
{
    return CpuTimer0.Count;
}

