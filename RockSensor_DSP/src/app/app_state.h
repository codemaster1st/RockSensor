/* 应用状态、共享缓冲和失败记录。业务模块内部使用，不放通信算法。 */
#ifndef APP_STATE_H_
#define APP_STATE_H_

#include "DSP28x_Project.h"

typedef enum
{
  APP_STATE_IDLE = 0,
  APP_STATE_CAPTURING,
  APP_STATE_PLAYING,
  APP_STATE_FULL,
  APP_STATE_ERROR
} app_state_t;

/* 实体均在app_state.c；AppState_Reset在启动时统一复位，运行中按下述职责维护。
 * 前台指主循环及其调用的命令/采集/存储/回放函数，不是独立并行任务。
 * volatile用于要求实际内存访问，不保证多字段一致快照或32位访问的原子性。
 * 保存和可选的严格校验使用停止采样后的缓冲；不要在ISR仍写入时修改或复用它。 */
/* SPI接收ISR写采集数据；采集停止后由保存层读取。
 * 严格校验开启时，回放还会读取它做保留段对照。 */
extern volatile Uint16 ADS1278_WrPage[];
/* 回放前台组包并交给RS485发送；SPI接收ISR不使用此发送缓冲。 */
extern Uint16 ADS1278_TxPacket[];
/* StartSampling清零，SPI接收ISR在整段写满后置1；前台据此结束本段。 */
extern volatile int FlagDatRdy;
/* 前台StartSampling/StopSampling写；命令和温压调度据此避开活动采样。 */
extern volatile int FlagSampling;
/* 前台NAND保存/校验流程写，采集协调层检查；不由SPI接收ISR更新。 */
extern volatile int FlagWrRdOK;
/* 已保存到RAM的16位字数：前台开段清零、ISR整帧写完后递增；不是点数。
 * 采集中轮询观察进度；保存前先StopSampling，再使用最终长度和缓冲。 */
extern volatile Uint32 Offset;
/* 前台NAND操作维护本次编程页数/最近状态；诊断层读取，ISR不写。 */
extern volatile Uint16 NandWritePages;
extern volatile Uint16 NandWriteStatus;
/* nand_log在扫描、保存、清空及失败恢复时维护下一可写段位置。 */
extern volatile Uint32 g_next_seg_idx;
/* PLAY入口归零，回放推进；日志清空/恢复也会校正，状态输出只读。 */
extern volatile Uint32 g_dump_seg_idx;
/* 采集协调层在保存后记录等待起点，单位ms，来自CpuTimer0.Count。 */
extern volatile Uint32 g_wait_start_ms;
/* 前台CaptureFailure记录最近失败及累计次数；存储层另有失败码兜底。
 * STAT/Watch读取；启动复位清零，不因成功执行一条命令自动清除。 */
extern volatile Uint16 g_fail_code;
extern volatile Uint16 g_fail_nand_status;
extern volatile Uint16 g_fail_page;
extern volatile Uint16 g_fail_word;
extern volatile Uint16 g_fail_expected;
extern volatile Uint16 g_fail_actual;
extern volatile Uint32 g_fail_seg_idx;
extern volatile Uint32 g_fail_info;
extern volatile Uint32 g_fail_count;
/* 前台采集协调维护ADS启停状态；清空流程也会复位。 */
extern Uint16 g_ads1278_stream_started;
/* 前台DRDY轮询的低电平锁存；采样启停时清除，防止同一次低电平重复启动SPI。 */
extern Uint16 g_drdy_low_latched;
/* StartSampling置1，SPI接收ISR丢弃首帧后清零。 */
extern volatile Uint16 g_first_frame_pending;
/* 命令入口、采集/存储/回放收尾及调度兜底可修改；SPI接收ISR不改整机状态。 */
extern volatile app_state_t g_app_state;
/* 命令层置位；采集/下载收尾或新任务入口清除，底层采集循环只读取。 */
extern volatile Uint16 g_stop_request;
/* 命令层登记“补齐两段三页提交后停止”；采集收尾/异常、清空及启动时清除。 */
extern volatile Uint16 g_stop_after_pair;
/* CLER命令置位，ServiceIdleCommands在非采集/非回放状态取走并清零后执行。 */
extern volatile Uint16 g_clear_request;
/* nand_log在扫描/保存/清空时维护波形数量和下一波形ID；命令/状态层读取。 */
extern volatile Uint32 g_wave_count;
extern volatile Uint32 g_next_wave_id;
/* 启动存储初始化写入几何检查结果；命令入口用它限制访问。 */
extern volatile Uint16 g_log_geometry_ok;
/* nand_log维护A段待提交状态及其元数据；采集停止判断读取pending。
 * pair表示同机两段波形拼三页NAND，非两台设备；复位/清空/恢复会重置。 */
extern volatile Uint16 g_pair_pending;
extern volatile Uint32 g_pair_seg_a_idx;
extern volatile Uint32 g_pair_seg_a_wave_id;
extern volatile Uint16 g_pair_seg_a_data_crc;
/* CAPS/CAPT入口设置本次采集间隔，单位ms；采集保存后的等待和段元数据读取。 */
extern volatile Uint32 g_capture_wait_ms;
/* 前台日志和回放共用页工作区；不在活动采样或SPI接收ISR中读写NAND。 */
extern Uint16 NAND_PageBuf[];
/* 严格校验开启时由nand_log编程后的回读校验使用，非SPI采集缓存。 */
extern Uint16 NAND_VerifyPageBuf[];
/* nand_log保存A段尾部，待B段到齐再合并提交；ISR不使用。 */
extern volatile Uint16 g_pair_tail_a[];

/* 仅启动初始化时调用；不清空NAND，不在采集中重置共享状态。 */
void AppState_Reset(void);
/* 前台记录诊断快照；不发送串口、不切换整机状态，调用者负责错误收尾。 */
void CaptureFailure(Uint16 code, Uint32 seg_idx, Uint16 page, Uint16 word,
                    Uint16 expected, Uint16 actual, Uint32 info);

#endif
