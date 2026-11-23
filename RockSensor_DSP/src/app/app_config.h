/* 应用参数和失败码。保持原数值；采样、等待、遥测预算不要混用单位。 */
#ifndef APP_CONFIG_H_
#define APP_CONFIG_H_

/* 只控制stdio/fputc直写SCI-B；0不关闭STAT、ACK、TV等协议输出。 */
#define SCIB_TEXT_OUTPUT_ENABLE    0U 
/* 应用层NAND恢复开关；playback.c另有同名本地开关，调整时一并核对。 */
#define RUNTIME_RECOVER_ENABLE     1U 
#define NAND_BOOT_INIT_RETRY_LIMIT  3U  /* 启动重试次数，不是等待毫秒数。 */

/* 保存完成后的额外等待，单位ms；温压耗时计入其中。
 * CAPS使用默认值；CAPT携带8位十六进制等待参数，至少取MIN_MS。 */
#define CAPTURE_WAIT_DEFAULT_MS     1000UL
#define CAPTURE_WAIT_MIN_MS         100UL
#define CAPT_PARAMETER_DIGITS       8U  /* 十六进制字符数。 */
#define CAPT_PARAMETER_TIMEOUT_MS   1000UL  /* 参数接收总期限，单位ms。 */

/* 温压低速调度参数，全部为ms；是尝试周期和软件预算，不是实测耗时。
 * READ_BUDGET须与tem_vol_detec.h中的READ_TIMEOUT配合核对。
 * 等待窗口先留READ+SEND+TAIL=22 ms；采样后再留SEND+TAIL=20 ms。
 * 仅在保存后等待的前10 ms尝试启动，具体条件见ServiceTemVol。 */
#define TEM_VOL_PERIOD_MS          1000UL
#define TEM_VOL_READ_BUDGET_MS      2UL
#define TEM_VOL_SEND_BUDGET_MS      10U
#define TEM_VOL_TAIL_GUARD_MS       10UL

/* 诊断编号，不是时间或硬件寄存器位；既有编号保持以便对照测试记录。
 * 其他模块可有本地失败码，定位时结合g_fail_info及报告消息判断。 */
#define FAIL_NONE                  0U 
#define FAIL_VERIFY_TOTAL_WORDS    6U 
#define FAIL_VERIFY_READ_PAGE      7U 
#define FAIL_VERIFY_DATA_MISMATCH  8U 
#define FAIL_BOOT_DRIVER_INIT      14U 
#define FAIL_BOOT_GEOMETRY         17U 
#define FAIL_CLER_GEOM             19U 
#define FAIL_CLER_RANGE            20U 
#define FAIL_CLER_ADDR             21U 
#define FAIL_CLER_ERASE            22U 
#define FAIL_CLER_NO_CODE          23U 
#define FAIL_CLER_UNCOVERED        24U 
#define FAIL_CLER_BADMARK_READ     49U 
#define FAIL_CLER_BADMARK_UNCOVERED 50U 
#define FAIL_CLER_RESET            51U
#define FAIL_CLER_RUNTIME_MAP      52U
#define FAIL_ADS1278_DRDY_TIMEOUT  53U

#endif
