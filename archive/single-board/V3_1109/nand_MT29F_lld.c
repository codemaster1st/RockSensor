/**
  @file
  Filename:		nand_MT29F_lld.c
  Description:  Library routines for the Software Drivers for NAND flash

  � 2012 Micron Technology, Inc. All Rights Reserved

 You have a license to reproduce, display, perform, produce derivative works of,
 and distribute (in original or modified form) the Program, provided that you
 explicitly agree to the following disclaimer:

   THIS PROGRAM IS PROVIDED "AS IT IS" WITHOUT WARRANTY OF ANY KIND, EITHER
   EXPRESSED OR IMPLIED, INCLUDING BUT NOT LIMITED TO, THE IMPLIED WARRANTY
   OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE. THE ENTIRE RISK
   AS TO THE QUALITY AND PERFORMANCE OF THE PROGRAM IS WITH YOU. SHOULD THE
   PROGRAM PROVE DEFECTIVE, YOU ASSUME THE COST OF ALL NECESSARY SERVICING,
   REPAIR OR CORRECTION.

********************************************************************************

   Version History.

   Ver.				No		Date     	Comments

   First release	1.0		07/2012
   Second release	1.1		03/2013		Added OTP functions

*******************************************************************************/

#include <string.h>

#include "nand_MT29F_lld.h"


/* Address comparison constants */
#define ADDR_A_EQ_B	0	/* A = B */
#define ADDR_A_LT_B	1	/* A < B */
#define ADDR_A_GT_B	2	/* A > B */


/* uncomment this line to show the address translation */
/* #define DEBUG_PRINT_ADDRESS */

#define FAIL_NAND_ERASE_ENTRY          30U
#define FAIL_NAND_ERASE_SETUP_CMD      31U
#define FAIL_NAND_ERASE_ADDR           32U
#define FAIL_NAND_ERASE_CONFIRM_CMD    33U
#define FAIL_NAND_ERASE_WAIT_READY     34U
#define FAIL_NAND_ERASE_READ_STATUS    35U
#define FAIL_NAND_ERASE_STATUS_FAIL    36U
#define FAIL_NAND_ERASE_RETURN         37U
#define FAIL_NAND_ERASE_WRITE_PROTECT  38U
#define FAIL_NAND_ERASE_DRIVER_INIT    39U
#define FAIL_BB_READ_ENTRY             40U
#define FAIL_BB_READ_PARAM             41U
#define FAIL_BB_READ_CMD               42U
#define FAIL_BB_READ_ADDR              43U
#define FAIL_BB_READ_WAIT_READY        44U
#define FAIL_BB_READ_STATUS            45U
#define FAIL_BB_READ_STATUS_FAIL       46U
#define FAIL_BB_READ_DATA              47U
#define FAIL_BB_READ_RETURN            48U

/* READY_15D: bounded NAND status polling. */
#define NAND_READY_TIMEOUT_MS          1000UL
#define NAND_READY_POLL_LIMIT          100000000UL
#define NAND_BB_MARKER_READ_OK                  0x00U
#define NAND_BB_MARKER_READ_OK_STATUS_FAIL      0x61U
#define NAND_BB_MARKER_READ_CMD_FAIL            0x62U
#define NAND_BB_MARKER_READ_ADDR_FAIL           0x63U
#define NAND_BB_MARKER_READ_WAIT_FAIL           0x64U
#define NAND_BB_MARKER_READ_DATA_FAIL           0x65U

/* state of the driver */
MT_uint8 driver_status = DRIVER_STATUS_NOT_INITIALIZED;
nand_addr_t Addr_Nand;
/* global structure with device info */
struct parameter_page_t device_info;
volatile MT_uint8 g_nand_erase_stage = 0U;
volatile MT_uint8 g_nand_erase_status_reg = 0xFFU;
volatile MT_uint8 g_nand_erase_return = 0xFFU;
volatile MT_uint32 g_nand_erase_in_lun = 0UL;
volatile MT_uint32 g_nand_erase_in_block = 0UL;
volatile MT_uint32 g_nand_erase_in_page = 0UL;
volatile MT_uint32 g_nand_erase_in_column = 0UL;
volatile MT_uint32 g_nand_erase_row0 = 0UL;
volatile MT_uint32 g_nand_erase_row1 = 0UL;
volatile MT_uint32 g_nand_erase_row2 = 0UL;
volatile MT_uint32 g_nand_erase_row_full = 0UL;
volatile MT_uint32 g_nand_erase_fail_bit = 0UL;
volatile MT_uint8 g_bb_read_stage = 0U;
volatile MT_uint8 g_bb_read_return = 0xFFU;
volatile MT_uint8 g_bb_read_status = 0xFFU;
volatile MT_uint32 g_bb_read_lun = 0UL;
volatile MT_uint32 g_bb_read_block = 0UL;
volatile MT_uint32 g_bb_read_page = 0UL;
volatile MT_uint32 g_bb_read_column = 0UL;
volatile MT_uint32 g_bb_read_row0 = 0UL;
volatile MT_uint32 g_bb_read_row1 = 0UL;
volatile MT_uint32 g_bb_read_row2 = 0UL;
volatile MT_uint32 g_bb_read_row = 0UL;
volatile MT_uint32 g_bb_read_len = 0UL;
volatile MT_uint32 g_bb_read_marker = 0xFFFFFFFFUL;
volatile MT_uint32 g_bb_read_failbit = 0UL;
volatile MT_uint32 g_nand_ready_timeout_count = 0UL;
volatile MT_uint32 g_nand_ready_last_elapsed_ms = 0UL;
volatile MT_uint32 g_nand_ready_last_poll_count = 0UL;
volatile MT_uint8 g_nand_init_last_status = NAND_SUCCESS;

/******************************************************************************
 * 						Internal functions, not API
 *****************************************************************************/



/* Internal functions */
MT_uint16 __as_uint16(MT_uint8 byte0, MT_uint8 byte1);
MT_uint32 __as_uint32(MT_uint8 byte0, MT_uint8 byte1, MT_uint8 byte2, MT_uint8 byte3);
void __as_string(MT_uint8 *src_ptr, char *dest_ptr, int start, int stop);
MT_uint8 __wait_for_ready(void);
MT_uint8 __is_valid_addr(nand_addr_t addr);
MT_uint8 __compare_addr(nand_addr_t first_addr, nand_addr_t second_addr);
void __build_cycle_addr(nand_addr_t addr, MT_uint8 *addr_cycle_stream);
MT_uint32 PLATFORM_GetTickMs(void);

/******************************************************************************
 *						NAND Low Level Driver Functions
 *****************************************************************************/

/**
    This function initialize the driver and it must be called before
    any other function

    @return Return code
    @retval NAND_DRIVER_STATUS_INITIALIZED
    @retval DRIVER_STATUS_NOT_INITIALIZED

    @StartSteps
  	@Step Flash Reset
  	@Step Read ONFI signature
  	@Step Read the parameter page
  	@EndSteps
 */

MT_uint8 Init_Driver(void) 
{
	flash_width onfi_signature[ONFI_SIGNATURE_LENGHT];
	MT_uint8 ret;

	/* check if the driver is previously initialized */
	if(DRIVER_STATUS_INITIALIZED == driver_status)
		return DRIVER_STATUS_INITIALIZED;

	/* initialize platform */
	PLATFORM_Init();

	/* reset at startup is mandatory */
	ret = NAND_Reset();
	g_nand_init_last_status = ret;
	if(NAND_SUCCESS != ret)
	{
		return driver_status;
	}

	/* read if this device is ONFI complaint */
	NAND_Read_ID_ONFI(onfi_signature);

	/* verify ONFI signature in the first field of parameter page */
	/*
	if(strcmp((const char *)onfi_signature, "ONFI") &&
		(NAND_BAD_PARAMETER_PAGE != NAND_Read_Param_Page(&device_info)))
		driver_status = DRIVER_STATUS_INITIALIZED;*/
	if((onfi_signature[0] == 'O')&&(onfi_signature[1] == 'N')&&(onfi_signature[2] == 'F')&&(onfi_signature[3] == 'I'))
	{
		ret = NAND_Read_Param_Page(&device_info);
		g_nand_init_last_status = ret;
		if(NAND_SUCCESS == ret)
		{
			driver_status = DRIVER_STATUS_INITIALIZED;
		}
	}
	else
	{
		g_nand_init_last_status = NAND_GENERIC_FAIL;
	}

	return driver_status;
}



MT_uint8 NAND_Erase_Chip(struct parameter_page_t dev)
{
	unsigned int i,j;
	
	for(j=0;j<dev.luns_per_ce;j++)
	{
		Addr_Nand.lun = j;
		Addr_Nand.page = 0;
		Addr_Nand.column = 0;
		for(i=0;i<dev.blocks_per_lun;i++)
		{
			Addr_Nand.block=i;
			if(NAND_Block_Erase(Addr_Nand) != NAND_SUCCESS)
			{
				return NAND_GENERIC_FAIL;
			}
		}
	}
	return NAND_SUCCESS;
}


/**
    The RESET (90h) command must be issued to all CE#s as the first command
    after power-on.

    @return Return code
    @retval NAND_TIMEOUT
    @retval NAND_SUCCESS

    @StartSteps
  	@Step Send reset command
  	@Step Wait for ready
  	@EndSteps
 */

MT_uint8 NAND_Reset(void) 
{
	MT_uint8 ret;

	/* init board transfer */
   PLATFORM_Open();

   /* send command and/or address */
   PLATFORM_SendCmd(CMD_RESET);

   /* wait (see datasheet for details) */
   PLATFORM_Wait(TIME_WB);
   ret = __wait_for_ready();

   /* close board transfer */
   PLATFORM_Close();

   return ret;
}

/**
    The READ ID (90h) command is used to read identifier codes programmed into the target.
    This command is accepted by the target only when all die (LUNs) on the target are
    idle.

    @param[out] flash_width *buffer: buffer contains device id

    @return Return code
    @retval NAND_SUCCESS

    @StartSteps
  	@Step Send read id command (90h)
  	@Step Send address for read id (00h)
  	@Step Wait tWHR nanoseconds before read
  	@Step Read the device id
  	@EndSteps
 */

MT_uint8 NAND_Read_ID(flash_width *buffer) 
{
	int i;

	/* verify if driver is initialized */
	if(DRIVER_STATUS_INITIALIZED != driver_status)
		return DRIVER_STATUS_NOT_INITIALIZED;

	/* init board transfer */
    PLATFORM_Open();

    /* send command and/or address */
    PLATFORM_SendCmd(CMD_READID);
    PLATFORM_SendAddr(ADDR_READ_ID);

    /* wait (see datasheet for details) */
    PLATFORM_Wait(TIME_WHR);

    /* read output */
    for(i=0; i<NUM_OF_READID_BYTES; i++)
    	buffer[i] = PLATFORM_ReadData();

    /* close board transfer */
    PLATFORM_Close();

    return NAND_SUCCESS;
}

/**
    The READ ID (90h) command is used to read ONFI signature programmed into the target.
    This command is accepted by the target only when all die (LUNs) on the target are
    idle.

    @param[out] flash_width *buffer: buffer contains device id

    @return Return code
    @retval NAND_SUCCESS

    @StartSteps
  	@Step Send read id command (90h)
  	@Step Send address for read id (00h)
  	@Step Wait tWHR nanoseconds before read
  	@Step Read the ONFI signature
  	@EndSteps
 */

MT_uint8 NAND_Read_ID_ONFI(flash_width *buffer) 
{
	MT_uint32 i;

	/* init board transfer */
    PLATFORM_Open();

    /* send command and/or address */
    PLATFORM_SendCmd(CMD_READID);
    PLATFORM_SendAddr(ADDR_READ_ID_ONFI);

    /* wait (see datasheet for details) */
    PLATFORM_Wait(TIME_WHR);

    /* read output */
    for(i=0; i<NUM_OF_READIDONFI_BYTES; i++)
    	buffer[i] = PLATFORM_ReadData() & 0xff;

    /* close board transfer */
    PLATFORM_Close();

    return NAND_SUCCESS;
}

/**
    The READ PARAMETER PAGE (ECh) command is used to read the ONFI parameter page
    programmed into the target. This command is accepted by the target only when all die
    (LUNs) on the target are idle.

    @param[out] flash_width *ppage: a filled structure with ONFI paramter page

    @return Return code
    @retval NAND_SUCCESS
    @retval NAND_TIMEOUT

    @StartSteps
  	@Step Send parameter page command (ECh)
  	@Step Send address for parameter page (00h)
  	@Step Wait tWB nanoseconds before read
  	@Step Wait for ready
  	@Step Read the content of the parameter page
  	@Step Parse the parameter page buffer and fill the data structure
  	@EndSteps
 */

MT_uint8 NAND_Read_Param_Page(param_page_t *ppage) 
{
	MT_uint8 rbuf[NUM_OF_PPAGE_BYTES];
	MT_uint8 ret;
	MT_uint32 i;

	/* init board transfer */
    PLATFORM_Open();

    /* send command and/or address */
    PLATFORM_SendCmd(CMD_READ_PARAM_PAGE);
    PLATFORM_SendAddr(ADDR_PARAM_PAGE);

    /* wait (see datasheet for details) */
    PLATFORM_Wait(TIME_WB);
    ret = __wait_for_ready();

    /* return if timeout */
    if (NAND_SUCCESS != ret)
    {
        PLATFORM_Close();
        return ret;
    }

    /* read output */
    for(i=0; i<NUM_OF_PPAGE_BYTES; i++)
    	rbuf[i] = PLATFORM_ReadData();

    /* close board transfer */
    PLATFORM_Close();

    /*
     * Fill the parameter page data structure in the right way
     */

    /* Parameter page signature (ONFI) */
	__as_string(rbuf, ppage->signature, 0, 3);

	/* check if the buffer contains a valid ONFI parameter page */
	if (strcmp(ppage->signature, "ONFI"))
		return NAND_BAD_PARAMETER_PAGE;

	/* Revision number */
	ppage->rev_num = __as_uint16(rbuf[4], rbuf[5]);

	/* Features supported */
	ppage->feature = __as_uint16(rbuf[6], rbuf[7]);

	/* Optional commands supported */
	ppage->command = __as_uint16(rbuf[8], rbuf[9]);

	/* Device manufacturer */
	__as_string(rbuf, ppage->manufacturer, 32, 43);

	/* Device part number */
	__as_string(rbuf, ppage->model, 44, 63);

	/* Manufacturer ID (Micron = 2Ch) */
	ppage->jedec_id = rbuf[64];

	/* Date code */
	ppage->date_code = __as_uint16(rbuf[65], rbuf[66]);

	/* Number of data bytes per page */
	ppage->data_bytes_per_page = __as_uint32(rbuf[80], rbuf[81], rbuf[82], rbuf[83]);

	/* Number of spare bytes per page */
	ppage->spare_bytes_per_page = __as_uint16(rbuf[84], rbuf[85]);

	/* Number of data bytes per partial page */
	ppage->data_bytes_per_partial_page = __as_uint32(rbuf[86], rbuf[87], rbuf[88], rbuf[89]);

	/* Number of spare bytes per partial page */
	ppage->spare_bytes_per_partial_page = __as_uint16(rbuf[90], rbuf[91]);

	/* Number of pages per block */
	ppage->pages_per_block = __as_uint32(rbuf[92], rbuf[93], rbuf[94], rbuf[95]);

	/* Number of blocks per unit */
	ppage->blocks_per_lun = __as_uint32(rbuf[96], rbuf[97], rbuf[98], rbuf[99]);

	/* Number of logical units (LUN) per chip enable */
	ppage->luns_per_ce = rbuf[100];

	/* Number of address cycles */
	ppage->num_addr_cycles = rbuf[101];

	/* Number of bits per cell (1 = SLC; >1= MLC) */
	ppage->bit_per_cell = rbuf[102];

	/* Bad blocks maximum per unit */
	ppage->max_bad_blocks_per_lun = __as_uint16(rbuf[103], rbuf[104]);

	/* Block endurance */
	ppage->block_endurance = __as_uint16(rbuf[105], rbuf[106]);

	/* Guaranteed valid blocks at beginning of target */
	ppage->guarenteed_valid_blocks = rbuf[107];

	/* Block endurance for guaranteed valid blocks */
	ppage->guarenteed_valid_blocks = __as_uint16(rbuf[108], rbuf[109]);

	/* Number of programs per page */
	ppage->num_programs_per_page = rbuf[110];

	/* Partial programming attributes */
	ppage->partial_prog_attr = rbuf[111];

	/* Number of bits ECC bits */
	ppage->num_ECC_bits_correctable = rbuf[112];

	/* Number of interleaved address bits */
	ppage->num_interleaved_addr_bits = rbuf[113];

	/* Interleaved operation attributes */
	ppage->interleaved_op_attr = rbuf[114];

    return ret;
}

/**
    The SET FEATURES (EFh) command writes the subfeature parameters (P1�P4) to the
    specified feature address to enable or disable target-specific features. This command is
    accepted by the target only when all die (LUNs) on the target are idle.

    @param[in] flash_width feature_address: address of the feature (use ADDDR_FEATURE_XXXX define)
    @param[out] flash_width subfeature: subfeature (use FEATURE_XXXX define)

    @return Return code
    @retval NAND_SUCCESS
    @retval NAND_TIMEOUT

    @StartSteps
  	@Step Send set feature command (EFh)
  	@Step Send address of feature
  	@Step Wait tADL nanoseconds
  	@Step Send sub feature value
  	@Step Wait tWB nanoseconds
  	@Step Wait for ready
  	@EndSteps
 */

MT_uint8 NAND_Set_Feature(flash_width feature_address, flash_width subfeature) 
{
	MT_uint8 ret;

	/* verify if driver is initialized */
	if(DRIVER_STATUS_INITIALIZED != driver_status)
		return DRIVER_STATUS_NOT_INITIALIZED;

	/* check if this feature/command is supported */
	if ((device_info.command & OPTIONAL_CMD_GET_FEATURES_AND_SET_FEATURES) == 0)
		return NAND_UNSUPPORTED;

	/* init board transfer */
	PLATFORM_Open();

	/* send command and/or address */
	PLATFORM_SendCmd(CMD_SET_FEATURE);
	PLATFORM_SendAddr(feature_address);

    /* wait (see datasheet for details) */
    PLATFORM_Wait(TIME_ADL);

	/* send sub-feature parameter */
	PLATFORM_SendData(subfeature);	/* p0 */
	PLATFORM_SendData(0x00);		/* p1 reserved */
	PLATFORM_SendData(0x00);		/* p2 reserved */
	PLATFORM_SendData(0x00);		/* p3 reserved */

    PLATFORM_Wait(TIME_WB);
    ret = __wait_for_ready();

    /* return if timeout */
    if (NAND_SUCCESS != ret)
    	return ret;

	/* close board transfer */
	PLATFORM_Close();

	return ret;
}

/**
    The GET FEATURES (EEh) command reads the subfeature parameters (P1�P4) from the
    specified feature address. This command is accepted by the target only when all die
    (LUNs) on the target are idle.

    @param[in] flash_width feature_address: address of the feature (use ADDDR_FEATURE_XXXX define)
    @param[out] flash_width: value of the selected feature

    @return Return code
    @retval NAND_SUCCESS
    @retval NAND_TIMEOUT

    @StartSteps
  	@Step Send get feature command (EEh)
  	@Step Send address of the feature
  	@Step Wait tWB nanoseconds
  	@Step Wait for ready
  	@Step Read data
  	@EndSteps
 */

MT_uint8 NAND_Get_Feature(flash_width feature_address, flash_width *subfeature) 
{
	flash_width ret;

	/* verify if driver is initialized */
	if(DRIVER_STATUS_INITIALIZED != driver_status)
		return DRIVER_STATUS_NOT_INITIALIZED;

	/* check if this feature/command is supported */
	if ((device_info.command & OPTIONAL_CMD_GET_FEATURES_AND_SET_FEATURES) == 0)
		return NAND_UNSUPPORTED;

	/* init board transfer */
	PLATFORM_Open();

	/* send command and/or address */
	PLATFORM_SendCmd(CMD_GET_FEATURE);
	PLATFORM_SendAddr(feature_address);

    /* wait (see datasheet for details) */
    PLATFORM_Wait(TIME_WB);
    ret = __wait_for_ready();

    /* return if timeout */
    if (NAND_SUCCESS != ret)
    	return ret;

	/* send sub-feature parameter */
    *subfeature = PLATFORM_ReadData(); /* p0 */
	/*
	 * skip p1, p2 and p3 because they are reserved and their value are 00h
	 */

	/* close board transfer */
	PLATFORM_Close();

	return ret;
}

/**
    The READ STATUS (70h) command returns the status of the last-selected die (LUN) on
    a target. This command is accepted by the last-selected die (LUN) even when it is busy
    (RDY = 0).

    @return Value of status register
    @retval flash_width: value of status register

    @StartSteps
  	@Step Send read status command (70h)
  	@Step Wait tWHR nanoseconds
  	@Step Read data
  	@EndSteps
 */

flash_width NAND_Read_Status() 
{
	flash_width ret;

	/* verify if driver is initialized */
	if(DRIVER_STATUS_INITIALIZED != driver_status)
		return DRIVER_STATUS_NOT_INITIALIZED;

	/* init board transfer */
	PLATFORM_Open();

	/* send command and/or address */
	PLATFORM_SendCmd(CMD_READ_STATUS);

	/* wait */
	PLATFORM_Wait(TIME_WHR);

	/* read value */
	ret = PLATFORM_ReadData();

	/* close board transfer */
	PLATFORM_Close();

	return ret;
}

/**
    The READ STATUS ENHANCED (78h) command returns the status of the addressed die
    (LUN) on a target even when it is busy (RDY = 0). This command is accepted by all die
    (LUNs), even when they are BUSY (RDY = 0).

    @param[in] nand_addr_t addr: any valid address within the LUN to check (column address is ignored)

    @return Value of status register
    @retval flash_width: value of status register

    @StartSteps
  	@Step Send read status command (78h)
  	@Step Wait tWHR nanoseconds
  	@Step Read data
  	@EndSteps
 */

flash_width NAND_Read_Status_Enhanced(nand_addr_t addr)
{
	flash_width ret;
	MT_uint8 row_address[5];

	/* verify if driver is initialized */
	if(DRIVER_STATUS_INITIALIZED != driver_status)
		return DRIVER_STATUS_NOT_INITIALIZED;

	/* check input parameters */
	if(NAND_SUCCESS != __is_valid_addr(addr))
		return NAND_INVALID_NAND_ADDRESS;

	/* check if this feature/command is supported */
	if ((device_info.command & OPTIONAL_CMD_READ_STATUS_ENHANCED) == 0)
		return NAND_UNSUPPORTED;
	
	__build_cycle_addr(addr, row_address);

	/* init board transfer */
	PLATFORM_Open();

	/* send command  */
	PLATFORM_SendCmd(CMD_READ_STATUS_ENHANCED);

	/* send row address (3rd, 4th, 5th cycle) */
	PLATFORM_SendAddr(row_address[2]);
	PLATFORM_SendAddr(row_address[3]);
	PLATFORM_SendAddr(row_address[4]);

	/* wait */
	PLATFORM_Wait(TIME_WHR);

	/* read value */
	ret = PLATFORM_ReadData();

	/* close board transfer */
	PLATFORM_Close();

	return ret;
}

/**
    Erase operations are used to clear the contents of a block in the NAND Flash array to
    prepare its pages for program operations.

    @param[in] nand_addr_t addr: any valid address within the block to erase (column address is ignored)

    @return Return code
    @retval NAND_SUCCESS
    @retval NAND_TIMEOUT

    @StartSteps
  	@Step Send erase block command (60h)
  	@Step Send row address of the block
  	@Step Send confirm command (D0h)
  	@Step Wait tWB nanoseconds
  	@Step Wait for ready
  	@Step Check status register value
  	@Read data
  	@EndSteps
 */

MT_uint8 NAND_Block_Erase(nand_addr_t addr) 
{
	MT_uint8 row_address[5];
	MT_uint8 status_reg;
	MT_uint8 ret;

	g_nand_erase_stage = FAIL_NAND_ERASE_ENTRY;
	g_nand_erase_status_reg = 0xFFU;
	g_nand_erase_return = 0xFFU;
	g_nand_erase_in_lun = addr.lun;
	g_nand_erase_in_block = addr.block;
	g_nand_erase_in_page = addr.page;
	g_nand_erase_in_column = addr.column;
	g_nand_erase_row0 = 0UL;
	g_nand_erase_row1 = 0UL;
	g_nand_erase_row2 = 0UL;
	g_nand_erase_row_full = 0UL;
	g_nand_erase_fail_bit = 0UL;

	/* verify if driver is initialized */
	if(DRIVER_STATUS_INITIALIZED != driver_status)
	{
		g_nand_erase_stage = FAIL_NAND_ERASE_DRIVER_INIT;
		g_nand_erase_return = DRIVER_STATUS_NOT_INITIALIZED;
		return DRIVER_STATUS_NOT_INITIALIZED;
	}

	/* check input parameters */
	if(NAND_SUCCESS != __is_valid_addr(addr))
	{
		g_nand_erase_stage = FAIL_NAND_ERASE_ADDR;
		g_nand_erase_return = NAND_INVALID_NAND_ADDRESS;
		return NAND_INVALID_NAND_ADDRESS;
	}

	__build_cycle_addr(addr, row_address);
	g_nand_erase_row0 = (MT_uint32)row_address[2];
	g_nand_erase_row1 = (MT_uint32)row_address[3];
	g_nand_erase_row2 = (MT_uint32)row_address[4];
	g_nand_erase_row_full = ((MT_uint32)row_address[2]) |
	                        (((MT_uint32)row_address[3]) << 8U) |
	                        (((MT_uint32)row_address[4]) << 16U);

	/* init board transfer */
	PLATFORM_Open();

	/* send command  */
	g_nand_erase_stage = FAIL_NAND_ERASE_SETUP_CMD;
	PLATFORM_SendCmd(CMD_ERASE_BLOCK);

	/* send row address (3rd, 4th, 5th cycle) */
	g_nand_erase_stage = FAIL_NAND_ERASE_ADDR;
	PLATFORM_SendAddr(row_address[2]);
	PLATFORM_SendAddr(row_address[3]);
	PLATFORM_SendAddr(row_address[4]);

	/* send confirm command */
	g_nand_erase_stage = FAIL_NAND_ERASE_CONFIRM_CMD;
	PLATFORM_SendCmd(CMD_ERASE_BLOCK_CONFIRM);

	/* wait */
	g_nand_erase_stage = FAIL_NAND_ERASE_WAIT_READY;
	PLATFORM_Wait(TIME_WB);
	ret = __wait_for_ready();

    /* return if timeout occurs */
    if (NAND_SUCCESS != ret)
    {
    	g_nand_erase_stage = FAIL_NAND_ERASE_WAIT_READY;
    	g_nand_erase_return = ret;
        PLATFORM_Close();
    	return ret;
    }

	g_nand_erase_stage = FAIL_NAND_ERASE_READ_STATUS;
	status_reg = NAND_Read_Status();
	g_nand_erase_status_reg = status_reg;

	/* close board transfer */
	PLATFORM_Close();

	/* check if erase is good */
	if(!(status_reg & STATUS_WRITE_PROTECTED))
	{
		g_nand_erase_stage = FAIL_NAND_ERASE_WRITE_PROTECT;
		g_nand_erase_return = NAND_ERASE_FAILED_WRITE_PROTECT;
		return NAND_ERASE_FAILED_WRITE_PROTECT;
	}

	if(status_reg & STATUS_FAIL)
	{
		g_nand_erase_status_reg = status_reg;
		g_nand_erase_stage = FAIL_NAND_ERASE_STATUS_FAIL;
		g_nand_erase_fail_bit = STATUS_FAIL;
		g_nand_erase_return = NAND_ERASE_FAILED;
		return NAND_ERASE_FAILED;
	}

	g_nand_erase_stage = FAIL_NAND_ERASE_RETURN;
	g_nand_erase_return = ret;
	return ret;
}

/**
    The READ PAGE (00h�30h) command copies a page from the NAND Flash array to its
    respective cache register and enables data output. This command is accepted by the die
    (LUN) when it is ready (RDY = 1, ARDY = 1).

    @param[in] nand_addr_t addr: address where to start reading
    @param[in] MT_uint32 lenght: number of byte (or word if x16 device) to read
    @param[out] flash_width *buffer: the buffer contains the data read from the flash

    @return Return code
    @retval DRIVER_STATUS_NOT_INITIALIZED
    @retval NAND_INVALID_NAND_ADDRESS
    @retval NAND_READ_FAILED
    @retval NAND_SUCCESS
    @retval NAND_TIMEOUT


    @StartSteps
  	@Step Send read command (00h)
  	@Step Send address (5 cycles)
  	@Step Send confirm command (30h)
  	@Step Wait for ready
  	@Step Check status register value
  	@EndSteps
 */

MT_uint8 NAND_Page_Read(nand_addr_t addr, flash_width *buffer, MT_uint32 lenght) 
{
	MT_uint8 row_address[5];
	MT_uint8 status_reg;
	MT_uint8 ret;
	MT_uint16 Byte0,Byte1;
	unsigned int i;

	/* verify if driver is initialized */
	if(DRIVER_STATUS_INITIALIZED != driver_status)
		return DRIVER_STATUS_NOT_INITIALIZED;

	/* check input parameters */
	if(NAND_SUCCESS != __is_valid_addr(addr))
		return NAND_INVALID_NAND_ADDRESS;

	/* x16 */
	if((device_info.feature & SUPPORTED_16_BIT_DATA_BUS_WIDTH) != 0) {
		if(lenght > (device_info.data_bytes_per_page >> 1) )
			return NAND_INVALID_LENGHT;
	}

	/* x8 */
	if(lenght > device_info.data_bytes_per_page)
		return NAND_INVALID_LENGHT;


	__build_cycle_addr(addr, row_address);

	/* init board transfer */
	PLATFORM_Open();

	/* send command  */
	PLATFORM_SendCmd(CMD_READ_MODE);

	/* send address */
	for(i=0; i<NUM_OF_ADDR_CYCLE; i++)
		PLATFORM_SendAddr(row_address[i]);

	/* return to read mode */
	PLATFORM_SendCmd(CMD_READ_CONFIRM);

	/* wait */
	ret = __wait_for_ready();

    /* return if timeout */
    if (NAND_SUCCESS != ret)
    {
        PLATFORM_Close();
        return ret;
    }

	/* read data */
	for(i=0; i<lenght/2; i++)
	{
		Byte0 = PLATFORM_ReadData();
		Byte1 = PLATFORM_ReadData();
		buffer[i] = (Byte0<<8)|Byte1;
	}
	
	/* read status register on exit */
	status_reg = NAND_Read_Status();

	/* close board transfer */
	PLATFORM_Close();

	if(status_reg & STATUS_FAIL)
		return NAND_READ_FAILED;

	return ret;
}

/**
    The PROGRAM PAGE (80h-10h) command enables the host to input data to a cache
    register, and moves the data from the cache register to the specified block and page
    address in the array of the selected die (LUN).

    @param[in] nand_addr_t addr: address where start reading
    @param[in] flash_width *buffer: the buffer contains the data to program into the flash
    @parma[in] MT_uint32 lenght: number of byte (or word) to program

    @return Return code
    @retval DRIVER_STATUS_NOT_INITIALIZED
    @retval NAND_INVALID_NAND_ADDRESS
    @retval NAND_PROGRAM_FAILED_WRITE_PROTECT
    @retval NAND_PROGRAM_FAILED
    @retval NAND_SUCCESS
    @retval NAND_TIMEOUT


    @StartSteps
  	@Step Send read command (00h)
  	@Step Send address (5 cycles)
  	@Step Send data
  	@Step Send confirm command (30h)
  	@Step Wait for ready
  	@Step Check status register value
  	@EndSteps
 */

MT_uint8 NAND_Page_Program(nand_addr_t addr, flash_width *buffer, MT_uint32 lenght) 
{
	MT_uint8 address[5];
	MT_uint8 status_reg;
	MT_uint8 ret;
	MT_uint32 k;
	MT_uint16 Hbyte;
	MT_uint16 Lbyte;
	int i;

	/* verify if driver is initialized */
	if(DRIVER_STATUS_INITIALIZED != driver_status)
		return DRIVER_STATUS_NOT_INITIALIZED;

	/* check input parameters */
	if(NAND_SUCCESS != __is_valid_addr(addr))
		return NAND_INVALID_NAND_ADDRESS;

	/* x16 */
	if((device_info.feature & SUPPORTED_16_BIT_DATA_BUS_WIDTH) != 0) {
		if(lenght > (device_info.data_bytes_per_page >> 1) )
			return NAND_INVALID_LENGHT;
	}

	/* x8 */
	if(lenght > device_info.data_bytes_per_page)
		return NAND_INVALID_LENGHT;

	__build_cycle_addr(addr, address);

	/* init board transfer */
	PLATFORM_Open();

	/* send command */
	PLATFORM_SendCmd(CMD_PAGE_PROGRAM);

	/* send address */
	for(i=0; i<NUM_OF_ADDR_CYCLE; i++)
		PLATFORM_SendAddr(address[i]);

	/* send data */
	for(k=0; k<lenght/2; k++)
	{
		Hbyte = buffer[k]>>8;
		PLATFORM_SendData(Hbyte);
		Lbyte = buffer[k]&0xff;
		PLATFORM_SendData(Lbyte);
		//PLATFORM_SendData(buffer[k]);
	}

	/* send command */
	PLATFORM_SendCmd(CMD_PAGE_PROGRAM_CONFIRM);

	/* wait until the program operation has completed before reading final status */
	PLATFORM_Wait(TIME_WB);
	ret = __wait_for_ready();
	if(NAND_SUCCESS != ret)
	{
		PLATFORM_Close();
		return ret;
	}

	status_reg = NAND_Read_Status();

	/* close board transfer */
	PLATFORM_Close();

	/* check if program is good */
	if(!(status_reg & STATUS_WRITE_PROTECTED))
		return NAND_PROGRAM_FAILED_WRITE_PROTECT;

	if(status_reg & STATUS_FAIL)
		return NAND_PROGRAM_FAILED;

	return ret;
}

/**
    The spare read function allows to read the spare area of a page.
    Please read the datasheet for more info about ECC-on-die feature.

    @param[in] nand_addr_t addr: address where to start reading (column is ignored)
    @param[in] MT_uint32 lenght: number of byte (or word) to read
    @parma[out] flash_width *buffer: the buffer contains the data read from the spare area

    @return Return code
    @retval DRIVER_STATUS_NOT_INITIALIZED
    @retval NAND_INVALID_NAND_ADDRESS
    @retval NAND_PROGRAM_FAILED_WRITE_PROTECT
    @retval NAND_PROGRAM_FAILED
    @retval NAND_SUCCESS
    @retval NAND_TIMEOUT


    @StartSteps
  	@Step Send read command (00h)
  	@Step Send address (5 cycles)
  	@Step Send data
  	@Step Send confirm command (30h)
  	@Step Wait for ready
  	@Step Check status register value
  	@EndSteps
 */

MT_uint8 NAND_Spare_Read(nand_addr_t addr, flash_width *buffer, MT_uint32 lenght) {
	MT_uint8 row_address[5];
	MT_uint8 status_reg;
	MT_uint8 ret;
	MT_uint32 k;
	int i;

	g_bb_read_stage = FAIL_BB_READ_ENTRY;
	g_bb_read_return = 0xFFU;
	g_bb_read_status = 0xFFU;
	g_bb_read_lun = addr.lun;
	g_bb_read_block = addr.block;
	g_bb_read_page = addr.page;
	g_bb_read_column = addr.column;
	g_bb_read_row0 = 0UL;
	g_bb_read_row1 = 0UL;
	g_bb_read_row2 = 0UL;
	g_bb_read_row = 0UL;
	g_bb_read_len = lenght;
	g_bb_read_marker = 0xFFFFFFFFUL;
	g_bb_read_failbit = 0UL;

	/* verify if driver is initialized */
	if(DRIVER_STATUS_INITIALIZED != driver_status)
	{
		g_bb_read_stage = FAIL_BB_READ_PARAM;
		g_bb_read_return = DRIVER_STATUS_NOT_INITIALIZED;
		return DRIVER_STATUS_NOT_INITIALIZED;
	}

	/* check input parameters */
	if(NAND_SUCCESS != __is_valid_addr(addr))
	{
		g_bb_read_stage = FAIL_BB_READ_PARAM;
		g_bb_read_return = NAND_INVALID_NAND_ADDRESS;
		return NAND_INVALID_NAND_ADDRESS;
	}

	if((device_info.feature & SUPPORTED_16_BIT_DATA_BUS_WIDTH) != 0) {
		/* x16 */
		if(lenght > (device_info.spare_bytes_per_page >> 1) )
		{
			g_bb_read_stage = FAIL_BB_READ_PARAM;
			g_bb_read_return = NAND_INVALID_LENGHT;
			return NAND_INVALID_LENGHT;
		}
	}

	/* x8 */
	if(lenght > device_info.spare_bytes_per_page)
	{
		g_bb_read_stage = FAIL_BB_READ_PARAM;
		g_bb_read_return = NAND_INVALID_LENGHT;
		return NAND_INVALID_LENGHT;
	}

	/* spare area starts after last main area byte */
	if((device_info.feature & SUPPORTED_16_BIT_DATA_BUS_WIDTH) == 0)
		/* x8 bus width */
		addr.column=device_info.data_bytes_per_page;
	else
		/* x16 bus width */
		addr.column=device_info.data_bytes_per_page >> 1;
	g_bb_read_column = addr.column;

	__build_cycle_addr(addr, row_address);
	g_bb_read_row0 = (MT_uint32)row_address[2];
	g_bb_read_row1 = (MT_uint32)row_address[3];
	g_bb_read_row2 = (MT_uint32)row_address[4];
	g_bb_read_row = ((MT_uint32)row_address[2]) |
	                (((MT_uint32)row_address[3]) << 8U) |
	                (((MT_uint32)row_address[4]) << 16U);

	/* init board transfer */
	PLATFORM_Open();

	/* send command */
	g_bb_read_stage = FAIL_BB_READ_CMD;
	PLATFORM_SendCmd(CMD_READ_MODE);

	/* send address */
	g_bb_read_stage = FAIL_BB_READ_ADDR;
	for(i=0; i<NUM_OF_ADDR_CYCLE; i++)
		PLATFORM_SendAddr(row_address[i]);

	/* return to read mode */
	g_bb_read_stage = FAIL_BB_READ_CMD;
	PLATFORM_SendCmd(CMD_READ_CONFIRM);

	/* wait */
	g_bb_read_stage = FAIL_BB_READ_WAIT_READY;
	ret = __wait_for_ready();

    /* return if timeout */
    if (NAND_SUCCESS != ret)
    {
    	g_bb_read_stage = FAIL_BB_READ_WAIT_READY;
    	g_bb_read_return = ret;
        PLATFORM_Close();
    	return ret;
    }

	/* read data */
	g_bb_read_stage = FAIL_BB_READ_DATA;
	for(k=0; k<lenght; k++)
	{
		buffer[k] = PLATFORM_ReadData();
		if(k == 0UL)
			g_bb_read_marker = ((MT_uint32)buffer[k]) & 0x000000FFUL;
	}

	/* read status register on exit */
	g_bb_read_stage = FAIL_BB_READ_STATUS;
	status_reg = NAND_Read_Status();
	g_bb_read_status = status_reg;

	/* close board transfer */
	PLATFORM_Close();

	if(status_reg & STATUS_FAIL)
	{
		g_bb_read_stage = FAIL_BB_READ_STATUS_FAIL;
		g_bb_read_failbit = STATUS_FAIL;
		g_bb_read_return = NAND_READ_FAILED;
		return NAND_READ_FAILED;
	}

	g_bb_read_stage = FAIL_BB_READ_RETURN;
	g_bb_read_return = ret;
	return ret;
}

/*
 * Read the raw bad block marker byte from the first spare/OOB position of a page.
 * This diagnostic path intentionally keeps the marker byte even if READ STATUS
 * reports STATUS_FAIL after the data phase. It is not used as the formal spare
 * read interface and does not change NAND_Spare_Read() semantics.
 */
MT_uint8 NAND_Read_BadBlockMarker_RawDiag(nand_addr_t addr, MT_uint32 *marker)
{
	MT_uint8 row_address[5];
	MT_uint8 status_reg;
	MT_uint8 ret;
	flash_width spare_word;
	int i;

	g_bb_read_stage = FAIL_BB_READ_ENTRY;
	g_bb_read_return = 0xFFU;
	g_bb_read_status = 0xFFU;
	g_bb_read_lun = addr.lun;
	g_bb_read_block = addr.block;
	g_bb_read_page = addr.page;
	g_bb_read_column = addr.column;
	g_bb_read_row0 = 0UL;
	g_bb_read_row1 = 0UL;
	g_bb_read_row2 = 0UL;
	g_bb_read_row = 0UL;
	g_bb_read_len = 1UL;
	g_bb_read_marker = 0xFFFFFFFFUL;
	g_bb_read_failbit = 0UL;

	if(marker == (MT_uint32 *)0)
	{
		g_bb_read_stage = FAIL_BB_READ_PARAM;
		g_bb_read_return = NAND_BB_MARKER_READ_DATA_FAIL;
		return NAND_BB_MARKER_READ_DATA_FAIL;
	}

	*marker = 0xFFFFFFFFUL;
	spare_word = (flash_width)0xFFFFU;

	if(DRIVER_STATUS_INITIALIZED != driver_status)
	{
		g_bb_read_stage = FAIL_BB_READ_PARAM;
		g_bb_read_return = NAND_BB_MARKER_READ_CMD_FAIL;
		return NAND_BB_MARKER_READ_CMD_FAIL;
	}

	addr.column = 0UL;
	if(NAND_SUCCESS != __is_valid_addr(addr))
	{
		g_bb_read_stage = FAIL_BB_READ_PARAM;
		g_bb_read_return = NAND_BB_MARKER_READ_ADDR_FAIL;
		return NAND_BB_MARKER_READ_ADDR_FAIL;
	}

	if((device_info.feature & SUPPORTED_16_BIT_DATA_BUS_WIDTH) == 0)
		addr.column = device_info.data_bytes_per_page;
	else
		addr.column = device_info.data_bytes_per_page >> 1;
	g_bb_read_column = addr.column;

	__build_cycle_addr(addr, row_address);
	g_bb_read_row0 = (MT_uint32)row_address[2];
	g_bb_read_row1 = (MT_uint32)row_address[3];
	g_bb_read_row2 = (MT_uint32)row_address[4];
	g_bb_read_row = ((MT_uint32)row_address[2]) |
	                (((MT_uint32)row_address[3]) << 8U) |
	                (((MT_uint32)row_address[4]) << 16U);

	PLATFORM_Open();

	g_bb_read_stage = FAIL_BB_READ_CMD;
	PLATFORM_SendCmd(CMD_READ_MODE);

	g_bb_read_stage = FAIL_BB_READ_ADDR;
	for(i=0; i<NUM_OF_ADDR_CYCLE; i++)
		PLATFORM_SendAddr(row_address[i]);

	g_bb_read_stage = FAIL_BB_READ_CMD;
	PLATFORM_SendCmd(CMD_READ_CONFIRM);

	g_bb_read_stage = FAIL_BB_READ_WAIT_READY;
	ret = __wait_for_ready();
	if(NAND_SUCCESS != ret)
	{
		g_bb_read_return = NAND_BB_MARKER_READ_WAIT_FAIL;
		PLATFORM_Close();
		return NAND_BB_MARKER_READ_WAIT_FAIL;
	}

	g_bb_read_stage = FAIL_BB_READ_DATA;
	spare_word = PLATFORM_ReadData();
	*marker = ((MT_uint32)spare_word) & 0x000000FFUL;
	g_bb_read_marker = *marker;

	g_bb_read_stage = FAIL_BB_READ_STATUS;
	status_reg = NAND_Read_Status();
	g_bb_read_status = status_reg;

	PLATFORM_Close();

	if(status_reg & STATUS_FAIL)
	{
		g_bb_read_stage = FAIL_BB_READ_STATUS_FAIL;
		g_bb_read_failbit = STATUS_FAIL;
		g_bb_read_return = NAND_BB_MARKER_READ_OK_STATUS_FAIL;
		return NAND_BB_MARKER_READ_OK_STATUS_FAIL;
	}

	g_bb_read_stage = FAIL_BB_READ_RETURN;
	g_bb_read_return = NAND_BB_MARKER_READ_OK;
	return NAND_BB_MARKER_READ_OK;
}

/*
 * Read the raw bad block marker byte from the first spare/OOB position of a page.
 * This is a read-only diagnostic helper; it does not change page read/program/erase semantics.
 */
MT_uint8 NAND_Read_BadBlockMarker(nand_addr_t addr, MT_uint32 *marker) 
{
	flash_width spare_word;
	MT_uint8 ret;

	if(marker == (MT_uint32 *)0)
	{
		g_bb_read_stage = FAIL_BB_READ_PARAM;
		g_bb_read_return = NAND_INVALID_NAND_ADDRESS;
		g_bb_read_marker = 0xFFFFFFFFUL;
		return NAND_INVALID_NAND_ADDRESS;
	}

	*marker = 0xFFFFFFFFUL;
	spare_word = (flash_width)0xFFFFU;
	addr.column = 0UL;

	ret = NAND_Spare_Read(addr, &spare_word, 1UL);
	if(ret == NAND_SUCCESS)
	{
		*marker = ((MT_uint32)spare_word) & 0x000000FFUL;
		g_bb_read_marker = *marker;
	}

	g_bb_read_return = ret;
	return ret;
}

/**
    The spare program function allows to program the spare area of a page.
    Please read the datasheet for more info about ECC-on-die feature.

    @param[in] nand_addr_t addr: address where to start reading
    @param[in] flash_width *buffer: the buffer contains the data to program into the flash
    @param[in] MT_uint32 lenght: number of byte (or word) to program

    @return Return code
    @retval DRIVER_STATUS_NOT_INITIALIZED
    @retval NAND_INVALID_NAND_ADDRESS
    @retval NAND_PROGRAM_FAILED_WRITE_PROTECT
    @retval NAND_PROGRAM_FAILED
    @retval NAND_SUCCESS
    @retval NAND_TIMEOUT


    @StartSteps
  	@Step Send program command (80h)
  	@Step Send address (5 cycles)
  	@Step Send data
  	@Step Send confirm command (30h)
  	@Step Wait for ready
  	@Step Check status register value
  	@EndSteps
 */

MT_uint8 NAND_Spare_Program(nand_addr_t addr, flash_width *buffer, MT_uint32 lenght) {
	MT_uint8 address[5];
	MT_uint8 status_reg;
	MT_uint8 ret;
	MT_uint32 k;
	int i;

	/* verify if driver is initialized */
	if(DRIVER_STATUS_INITIALIZED != driver_status)
		return DRIVER_STATUS_NOT_INITIALIZED;

	/* check input parameters */
	if(NAND_SUCCESS != __is_valid_addr(addr))
		return NAND_INVALID_NAND_ADDRESS;

	if((device_info.feature & SUPPORTED_16_BIT_DATA_BUS_WIDTH) != 0) {
		/* x16 */
		if(lenght > (device_info.spare_bytes_per_page >> 1) )
			return NAND_INVALID_LENGHT;
	}

	/* x8 */
	if(lenght > device_info.spare_bytes_per_page)
		return NAND_INVALID_LENGHT;

	/* spare area starts after last main area byte */
	if((device_info.feature & SUPPORTED_16_BIT_DATA_BUS_WIDTH) == 0)
		/* x8 bus width */
		addr.column=device_info.data_bytes_per_page;
	else
		/* x16 bus width */
		addr.column=device_info.data_bytes_per_page >> 1;

	__build_cycle_addr(addr, address);

	/* init board transfer */
	PLATFORM_Open();

	/* send command */
	PLATFORM_SendCmd(CMD_PAGE_PROGRAM);

	/* send address */
	for(i=0; i<NUM_OF_ADDR_CYCLE; i++)
		PLATFORM_SendAddr(address[i]);

	/* send data */
	for(k=0; k<lenght; k++)
		PLATFORM_SendData(buffer[k]);

	/* send command */
	PLATFORM_SendCmd(CMD_PAGE_PROGRAM_CONFIRM);

	/* wait until the spare program operation has completed before final status */
	PLATFORM_Wait(TIME_WB);
	ret = __wait_for_ready();
	if(NAND_SUCCESS != ret)
	{
		PLATFORM_Close();
		return ret;
	}

	status_reg = NAND_Read_Status();

	/* close board transfer */
	PLATFORM_Close();
	/* check if program is good */
	if(!(status_reg & STATUS_WRITE_PROTECTED))
		return NAND_PROGRAM_FAILED_WRITE_PROTECT;

	if(status_reg & STATUS_FAIL)
		return NAND_PROGRAM_FAILED;

	return ret;
}

/*
 * NAND_Read_Unique_Id
 */
MT_uint8 NAND_Read_Unique_Id(flash_width *buffer) 
{

	int i;
	MT_uint8 ret;

	/* verify if driver is initialized */
	if(DRIVER_STATUS_INITIALIZED != driver_status)
		return DRIVER_STATUS_NOT_INITIALIZED;

	/* init board transfer */
    PLATFORM_Open();

    /* send command and/or address */
    PLATFORM_SendCmd(CMD_READ_UNIQ_ID);
    PLATFORM_SendAddr(ADDR_READ_UNIQ_ID);

    /* wait (see datasheet for details) */
    PLATFORM_Wait(TIME_WB);

	ret = __wait_for_ready();

    /* return if timeout */
    if (NAND_SUCCESS != ret)
    	return ret;

    /* read output */
    for(i=0; i<NUM_OF_UNIQUEID_BYTES; i++)
    	buffer[i] = (MT_uint8) PLATFORM_ReadData();

    /* close board transfer */
    PLATFORM_Close();

    return NAND_SUCCESS;

}

/**
    The copy back function allow to copy a content of a page in another page
    without any byte is transferred to the host. The destination page must be erased.

    @param[in] nand_addr_t src_addr: address of source page
    @param[in] nand_addr_t dest_addr: source of destination page

    @return Return code
    @retval DRIVER_STATUS_NOT_INITIALIZED
    @retval NAND_INVALID_NAND_ADDRESS
    @retval NAND_PROGRAM_FAILED_WRITE_PROTECT
    @retval NAND_PROGRAM_FAILED
    @retval NAND_SUCCESS
    @retval NAND_TIMEOUT


    @StartSteps
  	@Step Send read command (00h)
  	@Step Send source address (5 cycles)
  	@Step Send read for internal data move command (35h)
  	@Step Wait for ready
  	@Step Send program for internal data move command (85h)
  	@Step Send destination address (5 cycles)
  	@Step Send confirm command (10h)
  	@Step Wait for ready
  	@Step Check status register value
  	@EndSteps
 */

MT_uint8 NAND_Copy_Back(nand_addr_t src_addr, nand_addr_t dest_addr) {
	MT_uint8 src_address_stream[NUM_OF_ADDR_CYCLE];
	MT_uint8 dest_address_stream[NUM_OF_ADDR_CYCLE];
	MT_uint8 status_reg;
	MT_uint8 ret;
//	MT_uint32 k;
	int i;

	/* verify if driver is initialized */
	if(DRIVER_STATUS_INITIALIZED != driver_status)
		return driver_status;

	/* check if this feature/command is supported */
	if ((device_info.command & OPTIONAL_CMD_COPYBACK) == 0)
		return NAND_UNSUPPORTED;

	/* check input parameters */
	if((NAND_SUCCESS != __is_valid_addr(src_addr)) || (NAND_SUCCESS != __is_valid_addr(dest_addr)))
		return NAND_INVALID_NAND_ADDRESS;

	/* check if the source and destination address are the same */
	if(!__compare_addr(src_addr, dest_addr))
		return NAND_INVALID_NAND_ADDRESS;

	/* check if odd to even copy back is supported */
	if ((device_info.command & SUPPORTED_ODD_TO_EVEN_PAGE_COPYBACK) == 0) {
		if(((src_addr.page & 1) != 0) && ((dest_addr.page & 1) == 0))
			return NAND_INVALID_NAND_ADDRESS;
		if(((src_addr.page & 1) == 0) && ((dest_addr.page & 1) != 0))
			return NAND_INVALID_NAND_ADDRESS;
	}

	/* copy back allows to move data from one page to another on the same plane */
	if(((src_addr.block & 1) != 0) && ((dest_addr.block & 1) == 0))
		return NAND_INVALID_NAND_ADDRESS;
	if(((src_addr.block & 1) == 0) && ((dest_addr.block & 1) != 0))
		return NAND_INVALID_NAND_ADDRESS;

	/* copy back is allowed only at the start of a page (ignoring column) */
	src_addr.column = 0;
	dest_addr.column = 0;

	/* build address cycles for source and destination address */
	__build_cycle_addr(src_addr, src_address_stream);
	__build_cycle_addr(dest_addr, dest_address_stream);

	/* init board transfer */
	PLATFORM_Open();

	/* send command */
	PLATFORM_SendCmd(CMD_READ_MODE);

	/* send source address */
	for(i=0; i<NUM_OF_ADDR_CYCLE; i++)
		PLATFORM_SendAddr(src_address_stream[i]);

	/* read for internal data move */

	/* send command */
	PLATFORM_SendCmd(CMD_READ_INTERNAL_DATA_MOVE);

    /* wait (see datasheet for details) */
	PLATFORM_Wait(TIME_WB);
	ret = __wait_for_ready();

    /* return if timeout */
    if (NAND_SUCCESS != ret)
    	return ret;

    /* program for internal data move */

	/* send command */
	PLATFORM_SendCmd(CMD_PROGRAM_INTERNAL_DATA_MOVE);

	/* send destination address */
	for(i=0; i<NUM_OF_ADDR_CYCLE; i++)
		PLATFORM_SendAddr(dest_address_stream[i]);

	PLATFORM_SendCmd(CMD_PAGE_PROGRAM_CONFIRM);

	/* wait (see datasheet for details) */
	PLATFORM_Wait(TIME_WB);
	ret = __wait_for_ready();

    /* return if timeout */
    if (NAND_SUCCESS != ret)
    	return ret;

	status_reg = NAND_Read_Status();

	/* close board transfer */
	PLATFORM_Close();

	/* check if program is good */
	if(!(status_reg & STATUS_WRITE_PROTECTED))
		return NAND_PROGRAM_FAILED_WRITE_PROTECT;

	if(status_reg & STATUS_FAIL)
		return NAND_PROGRAM_FAILED;

	return ret;
}

/*
 * NAND_Multiplane_Copy_Back
 */
MT_uint8 NAND_Multiplane_Copy_Back(void) {

	/*
	 * TO BE IMPLEMENTED
	 *
	 * Please contact Micron support for any request
	 */

	return NAND_UNIMPLEMENTED;

}

/*
 * NAND_Cache_Read
 */
MT_uint8 NAND_Cache_Read(void) {

	/*
	 * TO BE IMPLEMENTED
	 *
	 * Please contact Micron support for any request
	 */

	return NAND_UNIMPLEMENTED;

}

/*
 * NAND_Cache_Program
 */
MT_uint8 NAND_Cache_Program(void) {

	/*
	 * TO BE IMPLEMENTED
	 *
	 * Please contact Micron support for any request
	 */

	return NAND_UNIMPLEMENTED;

}

/*
 * NAND_Multiplane_Page_Program
 */
MT_uint8 NAND_Multiplane_Page_Program(void) {

	/*
	 * TO BE IMPLEMENTED
	 *
	 * Please contact Micron support for any request
	 */

	return NAND_UNIMPLEMENTED;

}

/*
 * NAND_Multiplane_Block_Erase
 */
MT_uint8 NAND_Multiplane_Block_Erase(void) {

	/*
	 * TO BE IMPLEMENTED
	 *
	 * Please contact Micron support for any request
	 */

	return NAND_UNIMPLEMENTED;

}

/**
    The LOCK command locks all of the blocks in the device. Locked blocks are write-protected
    from PROGRAM and ERASE operations.

    @return Return code
    @retval DRIVER_STATUS_NOT_INITIALIZED
    @retval NAND_SUCCESS

    @StartSteps
  	@Step Send lock command (2Ah)
  	@EndSteps
 */

MT_uint8 NAND_Lock(void) {

	/* verify if driver is initialized */
	if(DRIVER_STATUS_INITIALIZED != driver_status)
		return DRIVER_STATUS_NOT_INITIALIZED;

	/* init board transfer */
	PLATFORM_Open();

	/* send command */
	PLATFORM_SendCmd(CMD_LOCK);

	/* close board transfer */
	PLATFORM_Close();

	return NAND_SUCCESS;
}

/**
    By default at power-on, if LOCK is HIGH, all the blocks are locked and protected from
    PROGRAM and ERASE operations. If portions of the device are unlocked using the UNLOCK
    (23h) command, they can be locked again using the LOCK (2Ah) command.

    @param[in] nand_addr_t start_block: address of start block to unlock (column is ignored)
    @param[in] nand_addr_t end_block: address of end block to unlock (column is ignored)

    @return Return code
    @retval DRIVER_NOT_INITIALIZED
    @retval INVALID_NAND_ADDRESS
    @retval NAND_SUCCESS

    @StartSteps
  	@Step Send unlock low command (23h)
  	@Step Send start block address (row only cycles)
  	@Step Send unlock command (24h)
  	@Step Send end block address (row only cycles)
  	@EndSteps
 */

MT_uint8 NAND_Unlock(nand_addr_t start_block, nand_addr_t end_block) {
	MT_uint8 start_address_stream[NUM_OF_ADDR_CYCLE];
	MT_uint8 end_address_stream[NUM_OF_ADDR_CYCLE];

	/* verify if driver is initialized */
	if(DRIVER_STATUS_INITIALIZED != driver_status)
		return DRIVER_STATUS_NOT_INITIALIZED;

	/* check input parameters */
	if((NAND_SUCCESS != __is_valid_addr(start_block)) || (NAND_SUCCESS != __is_valid_addr(end_block)))
		return NAND_INVALID_NAND_ADDRESS;

	/* verify if start_block < end_block */
	if(ADDR_A_GT_B == __compare_addr(start_block, end_block) )
		return NAND_INVALID_NAND_ADDRESS;

	/* build address cycles for start and end block */
	__build_cycle_addr(start_block, start_address_stream);
	__build_cycle_addr(end_block, end_address_stream);

	/* init board transfer */
	PLATFORM_Open();

	/* send command */
	PLATFORM_SendCmd(CMD_BLOCK_UNLOCK_LOW);

	/* send row address (3rd, 4th, 5th cycle) */
	PLATFORM_SendAddr(start_address_stream[2]);
	PLATFORM_SendAddr(start_address_stream[3]);
	PLATFORM_SendAddr(start_address_stream[4]);

	/* send command */
	PLATFORM_SendCmd(CMD_BLOCK_UNLOCK_HIGH);

	/* send row address (3rd, 4th, 5th cycle) */
	PLATFORM_SendAddr(end_address_stream[2]);
	PLATFORM_SendAddr(end_address_stream[3]);
	PLATFORM_SendAddr(end_address_stream[4]);

	/* close board transfer */
	PLATFORM_Close();

	return NAND_SUCCESS;

}

/**
    The BLOCK LOCK READ STATUS (7Ah) command is used to determine the protection
    status of individual blocks.

    @param[in] nand_addr_t block_addr: address of block to check (column is ignored)

    @return Value of block status register
    @retval MT_uint8 block_lock_status_reg: value of block status register

    @StartSteps
  	@Step Send block lock read status command (7Ah)
  	@Step Send block address (row only cycles)
  	@EndSteps
 */

MT_uint8 NAND_Read_Lock_Status(nand_addr_t block_addr) 
{
	MT_uint8 block_addr_stream[NUM_OF_ADDR_CYCLE];
	MT_uint8 block_lock_status_reg;

	/* verify if driver is initialized */
	if(DRIVER_STATUS_INITIALIZED != driver_status)
		return DRIVER_STATUS_NOT_INITIALIZED;

	/* check input parameters */
	if(NAND_SUCCESS != __is_valid_addr(block_addr))
		return NAND_INVALID_NAND_ADDRESS;

	/* build address cycles for block address */
	__build_cycle_addr(block_addr, block_addr_stream);

	/* init board transfer */
	PLATFORM_Open();

	/* send command*/
	PLATFORM_SendCmd(CMD_BLOCK_LOCK_READ_STATUS);

	/* send row address (3rd, 4th, 5th cycle) */
	PLATFORM_SendAddr(block_addr_stream[2]);
	PLATFORM_SendAddr(block_addr_stream[3]);
	PLATFORM_SendAddr(block_addr_stream[4]);

	block_lock_status_reg = PLATFORM_ReadData();

	/* close board transfer */
	PLATFORM_Close();

	/* return the value of block status register */
	return block_lock_status_reg;

}

/*
 * NAND_Lock_Down
 */
MT_uint8 NAND_Lock_Down(void) {

	/*
	 * TO BE IMPLEMENTED
	 *
	 * Please contact Micron support for any request
	 */

	return NAND_UNIMPLEMENTED;

}

/*
 * NAND_Unlock_Down
 */
MT_uint8 NAND_Unlock_Down(void) {

	/*
	 * TO BE IMPLEMENTED
	 *
	 * Please contact Micron support for any request
	 */

	return NAND_UNIMPLEMENTED;

}



/******************************************************************************
 * 						Internal functions, not API
 *****************************************************************************/

/*
 * This function is used internally from the driver in order to know when
 * an operation (program or erase) is completed.
 */

#define BIT_USED_TO_POLL STATUS_RDY

MT_uint8 __wait_for_ready(void)
{
	MT_uint8 ret;
	MT_uint8 status_reg;
	MT_uint32 start_ms;
	MT_uint32 elapsed_ms;
	MT_uint32 poll_count;

	ret = NAND_SUCCESS;
	status_reg = 0U;
	start_ms = PLATFORM_GetTickMs();
	elapsed_ms = 0UL;
	poll_count = 0UL;

	PLATFORM_SendCmd(CMD_READ_STATUS);

	for(;;)
	{
		status_reg = (MT_uint8)PLATFORM_ReadData();

		if(BIT_USED_TO_POLL == (BIT_USED_TO_POLL & status_reg))
		{
			ret = NAND_SUCCESS;
			break;
		}

		poll_count++;
		elapsed_ms = (MT_uint32)(PLATFORM_GetTickMs() - start_ms);
		if((elapsed_ms >= NAND_READY_TIMEOUT_MS) ||
		   (poll_count >= NAND_READY_POLL_LIMIT))
		{
			ret = NAND_TIMEOUT;
			g_nand_ready_timeout_count++;
			g_nand_ready_last_elapsed_ms = elapsed_ms;
			g_nand_ready_last_poll_count = poll_count;
			break;
		}
	}

	PLATFORM_SendCmd(CMD_READ_MODE);
	return ret;
}

/*
 * Verify that an address is valid with the current
 * device size
 */
MT_uint8 __is_valid_addr(nand_addr_t addr) 
{
	if((addr.column < device_info.data_bytes_per_page) &&
			(addr.page < device_info.pages_per_block) &&
			(addr.block < device_info.blocks_per_lun) &&
			(addr.lun < device_info.luns_per_ce))
		return NAND_SUCCESS;
	return NAND_INVALID_NAND_ADDRESS;
}

/*
 * Compare two address
 */
MT_uint8 __compare_addr(nand_addr_t first_addr, nand_addr_t second_addr) 
{

	/* first_addr = second_addr */
	if((first_addr.lun == second_addr.lun) && \
		(first_addr.block == second_addr.block) && \
		(first_addr.page == second_addr.page) && \
		(first_addr.column == first_addr.column))
			return ADDR_A_EQ_B;

	/* first_addr > second_addr */
	if((first_addr.lun > second_addr.lun) && \
		(first_addr.block > second_addr.block) && \
		(first_addr.page > second_addr.page) && \
		(first_addr.column > first_addr.column))
			return ADDR_A_GT_B;

	/* first_addr < second_addr */
	return ADDR_A_LT_B;
}

/*
 * __as_uint16
 */
MT_uint16 __as_uint16(MT_uint8 byte1, MT_uint8 byte0) 
{
	#ifdef LITTLE_ENDIAN
		MT_uint16 temp0,temp1;
		temp0 = (MT_uint16)byte0;
		temp1 = (MT_uint16)byte1;
		temp0 &= 0xff;
		temp1 &= 0xff;
		return ((MT_uint16) ((temp0 << 8) | temp1));
	#endif
	#ifdef BIG_ENDIAN
		return ((MT_uint16) ((byte1 << 8) | byte0));
	#endif
}

/*
 * __as_uint32
 */
MT_uint32 __as_uint32(MT_uint8 byte3, MT_uint8 byte2, MT_uint8 byte1, MT_uint8 byte0) 
{
	#ifdef LITTLE_ENDIAN
		MT_uint32 temp0,temp1,temp2,temp3;
		temp0 = (MT_uint32)byte0;
		temp1 = (MT_uint32)byte1;
		temp2 = (MT_uint32)byte2;
		temp3 = (MT_uint32)byte3;
		temp0 &= 0xff;
		temp1 &= 0xff;
		temp2 &= 0xff;
		temp3 &= 0xff;
		return ((MT_uint32) ((temp0 << 24) | (temp1 << 16) | (temp2 << 8) | temp3));
	#endif
	#ifdef BIG_ENDIAN
		return ((MT_uint32) ((byte3 << 24) | (byte2 << 16) | (byte1 << 8) | byte0));
	#endif
}
/*
 * __as_string
 */
void __as_string(MT_uint8 *src_ptr, char *dest_ptr, int start, int stop) 
{
	#ifdef LITTLE_ENDIAN
		strncpy((char *)dest_ptr, (const char *)src_ptr+start, stop-start+1);
		dest_ptr[stop-start+1] = '\0';
	#endif
	#ifdef BIG_ENDIAN
		strncpy((char *)dest_ptr, (const char *)src_ptr+start, stop-start+1);
		dest_ptr[stop-start+1] = '\0';
	#endif
}

/*
 * __build_cycle_addr
 */
void __build_cycle_addr(nand_addr_t addr, MT_uint8 *addr_cycle_stream) 
{
//	int cycle;

	/* build the address cycle stream (64 pages per block) */
	if (device_info.pages_per_block == 64) 
	{

		/* Col 1 - I cycle */
		addr_cycle_stream[0] =
				(MT_uint8) BUILD_ADDR_ROW(COL(7), COL(6), COL(5), COL(4), COL(3), COL(2), COL(1), COL(0));

		/* Col 2 - II cycle */
		addr_cycle_stream[1] =
				(MT_uint8) BUILD_ADDR_ROW(LOW, LOW, COL(13), COL(12), COL(11), COL(10),COL(9),COL(8));

		/* Row 1 - III cycle */
		addr_cycle_stream[2] =
				(MT_uint8) BUILD_ADDR_ROW(BLOCK(1), BLOCK(0), PAGE(5), PAGE(4), PAGE(3), PAGE(2), PAGE(1), PAGE(0));

		/* Row 2 - IV cycle */
		addr_cycle_stream[3] =
				(MT_uint8) BUILD_ADDR_ROW(BLOCK(9), BLOCK(8), BLOCK(7), BLOCK(6), BLOCK(5), BLOCK(4), BLOCK(3), BLOCK(2));

		/* Row 3 - V cycle */
		addr_cycle_stream[4] =
				(MT_uint8) BUILD_ADDR_ROW(LOW, LOW, LOW, LOW, LUN(0), BLOCK(12), BLOCK(11), BLOCK(10));

	}

	/* build the address cycle stream (128 pages per block) */
	if ( device_info.pages_per_block == 128)  
	{

		/* Col 1 - I cycle */
		addr_cycle_stream[0] =
				(MT_uint8) BUILD_ADDR_ROW(COL(7), COL(6), COL(5), COL(4), COL(3), COL(2), COL(1), COL(0));

		/* Col 2 - II cycle */
		addr_cycle_stream[1] =
				(MT_uint8) BUILD_ADDR_ROW(LOW, LOW, COL(13), COL(12), COL(11), COL(10),COL(9),COL(8));

		/* Row 1 - III cycle */
		addr_cycle_stream[2] =
				(MT_uint8) BUILD_ADDR_ROW(BLOCK(0), PAGE(6), PAGE(5), PAGE(4), PAGE(3), PAGE(2), PAGE(1), PAGE(0));

		/* Row 2 - IV cycle */
		addr_cycle_stream[3] =
				(MT_uint8) BUILD_ADDR_ROW(BLOCK(8), BLOCK(7), BLOCK(6), BLOCK(5), BLOCK(4), BLOCK(3), BLOCK(2), BLOCK(1));

		/* Row 3 - V cycle */
		addr_cycle_stream[4] =
				(MT_uint8) BUILD_ADDR_ROW(LOW, LOW, LOW, LOW, LUN(0), BLOCK(11), BLOCK(10), BLOCK(9));

	}

	#ifdef DEBUG_PRINT_ADDRESS
	printf("DEBUG: addr: LUN=%x, BLOCK=%x, PAGE=%x, COL=%x\n", \
			addr.lun, addr.block, addr.page, addr.column);
	printf("DEBUG: addr_cycl = I=%x II=%x III=%x IV=%x V=%x\n", \
			addr_cycle_stream[0], addr_cycle_stream[1], addr_cycle_stream[2], addr_cycle_stream[3], addr_cycle_stream[4]);
	#endif
}



