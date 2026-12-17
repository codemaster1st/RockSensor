#ifndef NAND_LOG_H_
#define NAND_LOG_H_

#include "DSP28x_Project.h"
#include "ads1278_capture.h"
#include "nand_MT29F_lld.h"

/* NAND日志接口均由前台串行调用，共用页缓存；不能从SPI/Timer ISR进入。
 * word为16位字，page为NAND主区页，interval_ms为段后等待毫秒数。
 * 读写、扫描、擦除耗时取决于驱动和介质，不能套用温压2 ms预算。 */

#define NAND_PAGE_MAIN_BYTES       8192UL
#define NAND_PAGE_MAIN_WORDS       (NAND_PAGE_MAIN_BYTES / 2U)
#define NAND_PAGE_BUFFER_WORDS     NAND_PAGE_MAIN_WORDS
#define PAIR_PAGES                 3UL
#define SEGS_PER_PAIR              2UL
#define PAIR_FIRST_PAGE_WORDS      NAND_PAGE_MAIN_WORDS
#define SEG_TAIL_WORDS             (SEG_WORDS - PAIR_FIRST_PAGE_WORDS)
#define SEG_DATA_PAGES             2UL
#define PAIR_TAIL_PAGE_INDEX       2U
#define LOG_START_LUN              0UL
#define LOG_START_BLOCK            4UL
#define NAND_STRICT_VERIFY_ENABLE  0U
#define LOG_MAX_TRACKED_BLOCKS     4096UL
#define LOG_RUNTIME_BAD_WORD_BITS  16UL
#define LOG_RUNTIME_BAD_BITMAP_WORDS \
  ((LOG_MAX_TRACKED_BLOCKS + LOG_RUNTIME_BAD_WORD_BITS - 1UL) / \
   LOG_RUNTIME_BAD_WORD_BITS)

#define UART_PACKET_POINTS         16U
#define UART_PACKET_WORDS          (UART_PACKET_POINTS * (Uint16)ADS1278_FRAME_WORDS)
#define SEG_PACKET_COUNT           ((SEG_WORDS + UART_PACKET_WORDS - 1UL) / UART_PACKET_WORDS)
#define FAIL_SAVE_TOTAL_WORDS      1U
#define FAIL_SAVE_CAPACITY         2U
#define FAIL_SAVE_ERASE            3U
#define FAIL_SAVE_PROGRAM          4U
#define FAIL_SAVE_COMMIT_PROGRAM   5U
#define FAIL_SCAN_CAPACITY         15U
#define FAIL_SCAN_READ_PAGE        16U
#define FAIL_SAVE_PAIR_STATE       18U

#define SEG_MAGIC                  0x53454731UL
#define SEG_VERSION                0x0005U
#define SEG_VALID_FLAG             0xA55AU
#define SEG_COMMIT_MAGIC_INDEX     0U
#define SEG_COMMIT_VERSION_INDEX   2U
#define SEG_COMMIT_VALID_INDEX     3U
#define SEG_COMMIT_SEQ_INDEX       4U
#define SEG_COMMIT_POINTS_INDEX    6U
#define SEG_COMMIT_FRAME_INDEX     8U
#define SEG_COMMIT_TOTAL_INDEX     9U
#define SEG_COMMIT_PAGES_INDEX     11U
#define SEG_COMMIT_PACKETS_INDEX   12U
#define SEG_COMMIT_INTERVAL_INDEX  14U
#define SEG_COMMIT_WAVE_ID_INDEX   16U
#define SEG_COMMIT_DATA_CRC_INDEX  18U
#define SEG_COMMIT_CHANNEL_GROUP_INDEX 19U
#define SEG_COMMIT_HEAD_CRC_INDEX  20U
#define SEG_COMMIT_RECORD_WORDS    (SEG_COMMIT_HEAD_CRC_INDEX + 1UL)

#define SEG_A_TAIL_OFFSET          0UL
#define SEG_A_COMMIT_OFFSET        SEG_TAIL_WORDS
#define SEG_B_TAIL_OFFSET          (SEG_A_COMMIT_OFFSET + SEG_COMMIT_RECORD_WORDS)
#define SEG_B_COMMIT_OFFSET        (SEG_B_TAIL_OFFSET + SEG_TAIL_WORDS)
#define SEG_TV_RECORD_WORDS        7UL
#define SEG_TV_VALID_FLAG         0x0001U
#define SEG_A_TV_OFFSET            (SEG_B_COMMIT_OFFSET + SEG_COMMIT_RECORD_WORDS)
#define SEG_B_TV_OFFSET            (SEG_A_TV_OFFSET + SEG_TV_RECORD_WORDS)
#if ((SEG_B_TV_OFFSET + SEG_TV_RECORD_WORDS) > NAND_PAGE_MAIN_WORDS)
#error "Packed pair tail page does not fit (seg B TV record exceeds page boundary)"
#endif

#define DUAL_WORDS                 13UL
#define DUAL_OFFSET                (SEG_B_TV_OFFSET + SEG_TV_RECORD_WORDS)
#if DUAL_OFFSET + 2UL*DUAL_WORDS > NAND_PAGE_MAIN_WORDS
#error "Dual records overflow tail page"
#endif
typedef struct {
  Uint16 role;
  Uint32 run, seq, peer, first, span;
} dual_meta_t;

typedef struct
{
  Uint16 battery_mv;
  Uint16 temperature_raw;
  Uint16 flags;             /* 1表示本次采样成功，0表示本次失败。 */
  Uint16 crc;               /* 从NAND读取时返回记录中的CRC。 */
  Uint32 sampled_ms;
} segment_tv_t;

typedef struct
{
  Uint32 seg_idx;
  Uint32 wave_id;
  Uint32 points;
  Uint16 frame_words;
  Uint16 channel_group;
  Uint32 total_words;
  Uint32 data_pages;
  Uint32 packet_count;
  Uint32 interval_ms;
  Uint16 data_crc;
  Uint16 tv_present;        /* 1表示有完整且CRC正确的温压记录。 */
  segment_tv_t tv;
  dual_meta_t dual;      /* role=0 on legacy data or a bad association CRC */
} segment_meta_t;

#define LOG_CLEAR_FAIL_NONE        0U
#define LOG_CLEAR_FAIL_MARKER_READ 1U
#define LOG_CLEAR_FAIL_ERASE       2U
#define LOG_CLEAR_FAIL_RESET       3U
#define LOG_CLEAR_FAIL_RUNTIME_MAP 4U

typedef struct
{
  Uint16 fail_reason;
  Uint32 block;
  Uint16 page;
  Uint16 expected;
  Uint16 actual;
  Uint32 info;
  Uint32 known_bad_count;
  Uint32 new_bad_count;
  Uint32 retry_recovered_count;
  Uint32 marker_persist_fail_count;
  Uint32 last_bad_block;
} log_clear_result_t;

typedef struct
{
  Uint32 total_blocks;
  Uint32 good_blocks;
  Uint32 bad_blocks;
  Uint32 oob_bad_blocks;
  Uint32 runtime_bad_blocks;
  Uint32 unknown_blocks;
  Uint32 marker_read_fail_count;
  Uint32 health_basis_points;
  Uint32 last_marker_read_fail_block;
} log_health_stats_t;

typedef struct
{
  Uint32 new_bad_count;
  Uint32 retry_recovered_count;
  Uint32 marker_persist_fail_count;
  Uint32 last_bad_block;
} log_save_recovery_t;

/* 根据已初始化的device_info计算容量，不访问采样硬件。 */
Uint32 Log_PairsPerBlock(void);
Uint32 Log_SegmentsPerBlock(void);
Uint32 Log_MaxSegments(void);
/* 上电/清空后的运行坏块位图与映射缓存初始化；已有日志扫描前调用。 */
void Log_RuntimeBadInit(void);
/* 1表示介质几何参数符合当前固定日志布局，0表示不支持。 */
Uint16 Log_CheckGeometry(void);
/* 逻辑段映射到物理地址，可能读取坏块标记；page_in_slot为0..2。
 * 1成功、0失败；读取页需提供NAND_PAGE_MAIN_WORDS个16位字的有效缓存。 */
Uint16 Log_GetSegAddr(Uint32 seg_idx, Uint16 page_in_slot, nand_addr_t *addr);
Uint16 Log_ReadPage(Uint32 seg_idx, Uint16 page_in_slot, Uint16 *page_buf);
Uint16 Log_ProgramPage(Uint32 seg_idx, Uint16 page_in_slot, Uint16 *page_buf);
/* 以上页读写及本擦除接口均会阻塞，1成功、0失败；状态见NandWriteStatus。 */
Uint16 Log_EraseBlockForSegment(Uint32 seg_idx);
/* 复制最近保存的恢复统计；调用方提供有效result缓存。 */
void Log_GetLastSaveRecovery(log_save_recovery_t *result);
/* 以下提交记录辅助函数在RAM中处理；index按16位字编号，缓存须足够长。 */
void Commit_SetU32(Uint16 *page, Uint16 index, Uint32 value);
Uint32 Commit_GetU32(const Uint16 *page, Uint16 index);
void BuildCommitRecord(Uint16 *record, Uint32 seg_idx, Uint32 wave_id,
                       Uint32 total_words, Uint32 interval_ms,
                       Uint16 data_crc);
Uint16 ReadSegmentMetaFromPage(const Uint16 *page, Uint32 seg_idx,
                               segment_meta_t *meta);
/* 读取NAND尾页并检查元数据；1有效、0读取/记录检查失败，会改共用页缓存。 */
Uint16 ReadSegmentMeta(Uint32 seg_idx, segment_meta_t *meta);
Uint32 Log_GetScanHolePairCount(void);
Uint32 Log_GetScanLastHoleSegment(void);
/* 上电前台扫描并重建写入位置/有效段数；会阻塞。
 * 1表示本轮扫描结束(可能记录读取故障)，0表示无法启动扫描；需结合失败记录。 */
int Scan_next_segment(void);
/* CRC按每个16位字先高字节后低字节累计；word_count不是字节数。 */
Uint16 CRC16_WordsUpdate(Uint16 crc, const Uint16 *pdata, Uint32 word_count);
Uint16 CRC16_Words(const Uint16 *pdata, Uint32 word_count);
Uint32 WordsToPages(Uint32 words);
Uint32 WordsToPackets(Uint32 words);
Uint16 CommitPage_IsBlank(const Uint16 *page);
Uint16 NandPage_IsAllErased(const Uint16 *page, Uint32 word_count);
/* 保存失败后的前台恢复：丢弃待提交配对状态并推进写入位置，不重写原段。 */
void SkipFailedWriteSegment(void);
/* 兼容保留接口：当前实现直接返回1，不执行NAND整段读回校验。
 * 页级严格读回另受NAND_STRICT_VERIFY_ENABLE控制；下载另检查数据CRC。 */
Uint16 VerifySegmentData(Uint32 seg_idx, const Uint16 *pdata, Uint32 total_words);
/* 采样已停止后前台保存完整SEG_WORDS字，1接受成功、0失败。
 * tv指向本段温压快照，快照的CRC由保存层计算。
 * A段尾部暂存在RAM，B段保存时一并提交；1不总表示成对尾页已落盘。 */
int Save_capture_to_Nand(const Uint16 *pbuf, Uint32 total_words,
                         Uint32 interval_ms, const segment_tv_t *tv, const dual_meta_t *dual);
/* 维护前台操作，会阻塞；1完成、0失败，详细过程/原因写入result。 */
Uint16 Log_ClearStorage(log_clear_result_t *result);
/* 前台遍历日志区坏块标记，会阻塞；1已生成统计、0参数/范围错误。
 * 标记读取失败计入unknown等字段，返回1不代表所有块均健康。 */
Uint16 Log_GetHealthStats(log_health_stats_t *stats);

#endif
