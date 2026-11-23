/******************************************************************************
 * F28335 RAM linker command file.
 *
 * This file is for SARAM debug/loading. The Flash/standalone link command file
 * is F28335.cmd. This script uses the same source image as the Flash build;
 * only the section placement differs.
 ******************************************************************************/

MEMORY
{
PAGE 0:
   BEGIN      : origin = 0x000000, length = 0x000002
   RAML0      : origin = 0x008000, length = 0x001000
   RAML1      : origin = 0x009000, length = 0x001000
   RAML2      : origin = 0x00A000, length = 0x001000
   RAML3      : origin = 0x00B000, length = 0x001000

   ZONE7A     : origin = 0x200000, length = 0x00FC00
   CSM_RSVD   : origin = 0x33FF80, length = 0x000076
   CSM_PWL    : origin = 0x33FFF8, length = 0x000008
   ADC_CAL    : origin = 0x380080, length = 0x000009
   RESET      : origin = 0x3FFFC0, length = 0x000002
   IQTABLES   : origin = 0x3FE000, length = 0x000B50
   IQTABLES2  : origin = 0x3FEB50, length = 0x00008C
   FPUTABLES  : origin = 0x3FEBDC, length = 0x0006A0
   BOOTROM    : origin = 0x3FF27C, length = 0x000D44

PAGE 1:
   BOOT_RSVD  : origin = 0x000002, length = 0x00004E
   RAMM0      : origin = 0x000050, length = 0x0003B0
   RAMM1      : origin = 0x000400, length = 0x000400
   RAML4_5    : origin = 0x00C000, length = 0x004000

   ZONE6B     : origin = 0x100000, length = 0x080000
}

SECTIONS
{
   codestart        : > BEGIN,     PAGE = 0

#ifdef __TI_COMPILER_VERSION__
   #if __TI_COMPILER_VERSION__ >= 15009000
   .TI.ramfunc      : LOAD = RAML0,
                      RUN = RAML0,
                      LOAD_START(_RamfuncsLoadStart),
                      LOAD_END(_RamfuncsLoadEnd),
                      RUN_START(_RamfuncsRunStart),
                      LOAD_SIZE(_RamfuncsLoadSize),
                      PAGE = 0
   #else
   ramfuncs         : LOAD = RAML0,
                      RUN = RAML0,
                      LOAD_START(_RamfuncsLoadStart),
                      LOAD_END(_RamfuncsLoadEnd),
                      RUN_START(_RamfuncsRunStart),
                      LOAD_SIZE(_RamfuncsLoadSize),
                      PAGE = 0
   #endif
#endif

   /* Allow new foreground code to use spare L0 after the original code banks.
    * The capture ramfunc section and all acquisition data placements stay put. */
   .text            : >> RAML1 | RAML2 | RAML3 | RAML0, PAGE = 0
   .InitBoot        : > RAML1,     PAGE = 0
   .cinit           : > RAML0,     PAGE = 0
   .pinit           : > RAML0,     PAGE = 0
   .switch          : > RAML0,     PAGE = 0
   .econst          : > RAML3,     PAGE = 0

   IQmath           : > RAML1,     PAGE = 0
   IQmathTables     : > IQTABLES,  PAGE = 0, TYPE = NOLOAD
   FPUmathTables    : > FPUTABLES, PAGE = 0, TYPE = NOLOAD

   .stack           : > RAMM1,     PAGE = 1
   .esysmem         : > RAMM1,     PAGE = 1
   ADCDATA          : > RAML4_5,   PAGE = 1
   .ebss            : >> RAML4_5 | RAMM0, PAGE = 1
   .cio             : > RAMM0,     PAGE = 1

   DMARAML4         : > RAML4_5,   PAGE = 1
   DMARAML5         : > RAML4_5,   PAGE = 1
   ZONE6DATA        : > RAML4_5,   PAGE = 1

   .reset           : > RESET,     PAGE = 0, TYPE = DSECT
   csm_rsvd         : > CSM_RSVD,  PAGE = 0, TYPE = DSECT
   csmpasswds       : > CSM_PWL,   PAGE = 0, TYPE = DSECT
   .adc_cal         : load = ADC_CAL, PAGE = 0, TYPE = NOLOAD
}
