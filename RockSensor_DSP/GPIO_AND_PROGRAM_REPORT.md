# GPIO 与程序功能报告

生成日期：2026-09-16  
工程：`D:\rock\spi_loopback_interrupts_test_V7.66_for_new`  
本次更新：将 U23 RS485 方向控制从 GPIO80 迁移至 GPIO8（PCB 网名 PWM5A），同步引脚检查；参考 PCB 检查其他流程，不修改其实现。详细结论见 [GPIO8 迁移与 PCB 核查](docs/GPIO8_PCB_REVIEW_20260916.md)。后文历史构建修复记录保留其当时路径。

## 1. 审计结论与边界

本工程是 TMS320F28335 上的 ADS1278 分段采集、NAND 日志保存、SCI-B/RS485 命令控制与数据回放程序。虽然工程名带有 SPI loopback，当前 SPI 的 `SPILBK=0`，运行的是外部 ADC 采集流程。

当前板级代码显式配置 **33 个 GPIO**：

- 普通 GPIO 8 个：8、10、11、47、50、51、57、81。
- SCI-B 2 个：18、19。
- SPI-A 3 个：54、55、56。
- XINTF 20 个：30、31、37、38、64～79。

这里的“配置”不等于每根线都承载有效数据。GPIO47/81 保留旧配置并固定低，当前 PCB 的未用 U31 实际通过 XA19/GPIO29 和外部下拉控制；GPIO54 输出占位数据；GPIO64～71 配置为高 8 位数据总线，但标准 NAND 页读写并未利用这些高 8 位数据。相关判断见下文及本次 PCB 核查报告。

结论依据是当前实际源码及外部链接依赖，不采用旧文档或 `Debug/syscfg` 作为配置依据。GPIO 编号不是芯片封装焊盘编号。已对照项目 PCB 原理图及 U23 改线截图：GPIO8 是 DSP 第17脚；NAND 读选通使用专用 XRD 第149脚；ADC 主时钟使用专用 XCLKOUT 第138脚。实物改线、装配及波形仍需板上验证。

## 2. 代码结构与职责

| 文件/目录 | 实际职责 |
| --- | --- |
| `main.c` | 系统启动、命令滑动窗口、状态机、采集/保存协调、清除操作入口、定时器、状态与故障记录 |
| `src/bsp/board.c` | 唯一板级 GPIO 复用/方向/上下拉初始化，以及 NAND XINTF 时序 |
| `src/bsp/board.h` | `BOARD_*` GPIO 寄存器别名和板级初始化声明 |
| `src/app/ads1278_capture.c/.h` | SPI 外设初始化、DRDY 轮询、FIFO 中断、帧筛选、采集启停和超时 |
| `src/app/nand_log.c/.h` | 日志布局、逻辑块映射、坏块管理、段保存、commit、CRC、启动扫描和健康统计 |
| `src/app/playback.c/.h` | NAND 段读回、回放分包、接收窗口、停止及损坏段处理 |
| `src/app/rs485_wave.c/.h` | 状态文本发送、中文命令反馈、十六进制输出和 RS485 方向切换 |
| `UART485.C` | SCI-B 初始化、字节发送、波形包组装及包 CRC |
| `nand_hw_if.c` | NAND 命令/地址/数据映射访问、写保护、等待和计时接口 |
| `nand_MT29F_lld.c` | NAND 芯片初始化、ID/ONFI、页读写、擦除、OOB 和状态轮询 |
| `DSP2833x_CpuTimers.c`、`DSP2833x_MemCopy.c` | TI 定时器支持和 RAM 函数拷贝 |
| `.project` 链接资源 | TI 启动汇编、时钟、PIE、默认中断和全局寄存器定义 |
| `28335_RAM_lnk.cmd`、`F28335.cmd` | RAM/Flash 链接布局 |
| `tools/build_firmware.ps1` | 直接从当前源码和项目链接列表构建固件 |
| `tools/check_board_pins.py` | GPIO 配置集合、归属、方向、旧入口和可选基线时序检查 |

`app_command.c/.h` 仍是占位模块，命令解析实际在 `main.c`。`*.draft` 不参与编译。`include/`、`src/drivers/`、`src/ti/` 等预留目录不代表已有实现。

应用代码通过 `board.h` 的寄存器别名直接读写 GPIO，没有增加采样路径函数调用开销。旧 `DSP2833x_Sci.c`、`DSP2833x_Xintf.c`、`empty.syscfg` 已在上一轮整理中移除，外部 `DSP2833x_Spi.c` 也已取消链接。

## 3. GPIO 完整清单

### 3.1 普通 GPIO、SCI 和 SPI

表中复用值为当前源码实际写入 GPIO MUX 的数值。“初值”指完成板级初始化后的设置，不代表上电复位瞬间的外部电平。

| GPIO | 信号/用途 | 复用值 | 方向 | 初始化/上下拉 | 运行行为和证据 |
| --- | --- | --- | --- | --- | --- |
| 8 | U23 RS485 通道2 /RE+DE，网名 PWM5A | 0 | 输出 | 低；内部上拉开启 | 原 GPIO80 功能迁移至此；发送前置高，发送完成后置低；使用普通 GPIO 模式 |
| 10 | LED_D4，采集忙指示 | 0 | 输出 | 低；内部上拉关闭 | `CaptureBusy_Set(1)` 在采集开始置高，采集和保存处理结束/失败置低 |
| 11 | LED_D5，等待指示接口 | 0 | 输出 | 低；内部上拉关闭 | `Led_SetWait()` 控制；当前启动路径置低；`error()` 的调用位于当前关闭的恢复模式分支，因此不是已启用的自动错误灯 |
| 18 | SCI-B TX | 2 | 外设输出 | 内部上拉开启 | SCI-B 文本、状态和波形数据输出 |
| 19 | SCI-B RX | 2 | 外设输入 | 内部上拉开启；输入资格为异步，QSEL=3 | `ServiceCommandRx()` 从 SCI 接收缓冲读取命令 |
| 30 | XINTF XA18 / NAND ALE | 3 | 外设输出 | 内部上拉开启；由 NAND 初始化配置 | 访问 `0x240000` 时选择地址锁存 |
| 31 | XINTF XA17 / NAND CLE | 3 | 外设输出 | 本函数不显式设置上下拉 | 访问 `0x220000` 时选择命令锁存 |
| 37 | XINTF XZCS7 / NAND CE | 3 | 外设输出 | 本函数不显式设置上下拉 | NAND 映射地址属于 Zone7 |
| 38 | XINTF XWE0 / NAND WE | 3 | 外设输出 | 本函数不显式设置上下拉 | 写命令、地址或数据时由总线产生写选通 |
| 47 | 旧 RS485 通道3 控制配置 | 0 | 输出 | 固定低；内部上拉开启 | 初始化后无动态切换；本次图纸U31实际接GPIO29，不能认为GPIO47控制U31 |
| 50 | ADS1278 DRDY | 0 | 输入 | 内部上拉开启；未单独设置 QSEL | 启动同步及采样泵轮询，低电平触发一帧读取 |
| 51 | NAND nWP | 0 | 输出 | 高；内部上拉开启 | 初始化和每次 `PLATFORM_Open()` 释放写保护；拉低接口存在，但当前业务未调用 |
| 54 | SPI-A SIMO | 1 | 外设输出 | 内部上拉开启；未单独设置 QSEL | SPI 每帧发送 12 个零字；该输出是占位数据，不能据此认定 ADC 需要此输入或已连接 |
| 55 | SPI-A SOMI | 1 | 外设输入 | 内部上拉开启；未单独设置 QSEL | ADC 数据进入 SPI 接收 FIFO |
| 56 | SPI-A CLK | 1 | 外设输出 | 内部上拉开启；未单独设置 QSEL | 主机 SPI 移位时钟；与 ADC 转换主时钟不是同一概念 |
| 57 | ADS1278 nSYNC | 0 | 输出 | 低；内部上拉开启 | `ADS1278_OnOff(ON/OFF)` 置高/低；它不是 SPISTE，也不是 ADC 电源开关 |
| 81 | 旧 RS485 通道1 控制配置 | 0 | 输出 | 固定低；内部上拉开启 | 初始化后无动态切换；本次图纸网名XZA9，未见接至RS485方向端 |

上述输出先设置数据锁存器，再使能输出方向。GPIO47/81 虽无运行期切换，但有静态电平用途。

### 3.2 NAND 数据总线：逐脚映射

以下 16 个 GPIO 均配置为复用值 3，由 XINTF 控制双向读写，未逐脚设置 GPIO DIR、上拉或输入资格。映射关系为 `XDn = GPIO(79-n)`。

| GPIO | XINTF 信号 | 当前标准页读写中的数据作用 |
| --- | --- | --- |
| 64 | XD15 | 高字节位7；写周期不承载有效字节数据，读回被屏蔽 |
| 65 | XD14 | 高字节位6；写周期不承载有效字节数据，读回被屏蔽 |
| 66 | XD13 | 高字节位5；写周期不承载有效字节数据，读回被屏蔽 |
| 67 | XD12 | 高字节位4；写周期不承载有效字节数据，读回被屏蔽 |
| 68 | XD11 | 高字节位3；写周期不承载有效字节数据，读回被屏蔽 |
| 69 | XD10 | 高字节位2；写周期不承载有效字节数据，读回被屏蔽 |
| 70 | XD9 | 高字节位1；写周期不承载有效字节数据，读回被屏蔽 |
| 71 | XD8 | 高字节位0；写周期不承载有效字节数据，读回被屏蔽 |
| 72 | XD7 | 每次字节传输的 bit7 |
| 73 | XD6 | 每次字节传输的 bit6 |
| 74 | XD5 | 每次字节传输的 bit5 |
| 75 | XD4 | 每次字节传输的 bit4 |
| 76 | XD3 | 每次字节传输的 bit3 |
| 77 | XD2 | 每次字节传输的 bit2 |
| 78 | XD1 | 每次字节传输的 bit1 |
| 79 | XD0 | 每次字节传输的 bit0 |

关键区别：外部头文件定义 `BUS_WIDTH_16BIT=1`，XINTF 的 `XSIZE=3`，但是 `PLATFORM_ReadData()` 返回 `NAND_Data & 0x00FF`；`NAND_Page_Read()` 连读两次再拼成一个 16-bit RAM 字；`NAND_Page_Program()` 将一个 RAM 字拆成高、低两个字节分别发送。因此“16-bit 总线配置”不能表述为“每次 NAND 周期传输 16 位有效数据”。GPIO64～71 的物理连接和能否停止复用需要结合硬件确认，本次仅记录现状。

### 3.3 当前未配置的 GPIO

在 GPIO0～GPIO87 范围内，以下 55 个编号未被当前 BSP 分配：

`0～7、9、12～17、20～29、32～36、39～46、48～49、52～53、58～63、80、82～87`。

这只表示当前代码未配置它们，并不表示 PCB 上未连接或可以任意使用。尤其 GPIO34 不再作为 NAND BUSY 轮询输入，GPIO28/36 不再用作 XINTF 其他区片选，GPIO29/36/62/63 不再承担 SCI-A/C 通信。TI 芯片头文件中保留这些 GPIO 的寄存器位定义是正常的。

`Debug/syscfg/f2833x_pinmux.*` 为历史生成文件，可能仍列出旧引脚，当前工程不调用其中初始化函数。ADC 主时钟、模式、掉电选择及 NAND 专用读选通的完整连线不由此 GPIO 清单覆盖。

## 4. 初始化顺序和外设参数

启动顺序：

1. 清零采集、日志、回放、故障和命令状态。
2. `InitSysCtrl()` 初始化时钟；关闭中断，拷贝 RAM 函数并执行 `InitFlash()`。
3. `Board_InitPins()` 设置普通 GPIO、SCI-B、SPI-A 引脚。
4. `scib_echoback_init()` 配置 SCI-B。
5. 初始化 PIE、SPI 和 Timer0，安装 SPI RX 与 Timer0 中断向量。
6. 使能中断，NAND 初始化最多尝试 3 次，失败重试间隔为 100 个软件毫秒。
7. `Init_Driver() → PLATFORM_Init() → Board_InitNandBus()` 设置 XINTF 引脚及时序，随后识别 NAND 参数。
8. 检查 NAND 几何，初始化坏块状态，扫描已有日志，进入 IDLE、FULL 或 ERROR，并发送 `READY_15H` 等文本。
9. 主循环先处理命令，再执行当前状态对应的服务函数。

| 外设 | 当前配置 |
| --- | --- |
| Timer0 | `ConfigCpuTimer(..., 90.0, 1000.0)`，按 90 MHz 配置 1 ms 周期；中断增加 `CpuTimer0.Count` |
| SPI-A | 主机、16-bit 字、非回环；CLKPOLARITY=0、CLK_PHASE=0、SPIBRR=3；RX FIFO 阈值为12字 |
| SCI-B | `SCICCR=0x0007`，8位数据、无校验、1停止位；通过轮询接收 |
| XINTF | XTIMCLK=1、WRBUFF=3、CLKOFF=0、CLKMODE=1、HOLD=0 |
| Zone6/Zone7 时序 | 写/读 lead=1、active=3、trail=1；X2TIMING=0、USEREADY=0、READYMODE=0、XSIZE=3 |

当前外部 TI 依赖中 PLLCR=6、DIVSEL=2（/2）、LOSPCP=1。PCB 的 X1 标称30 MHz，对应 SYSCLK 为90 MHz、LSPCLK 为45 MHz，SPI CLK 约11.25 MHz、XCLKOUT 为22.5 MHz。SCI-B 当前28335编译分支设置 BRR=47，在上述时钟下波特率约117187.5 bit/s，而不是从宏名称直接推断为精确115200。以上为图纸和配置推算，实际频率尚未测量。

外部头文件仍使用 `CPU_FRQ_150MHZ` 分支名称，但 `CPU_RATE=11.111L` 已按90 MHz设置，`DELAY_US` 与Timer0采用的标称频率一致。文中的时间仍是程序配置值，不代表已完成板上测量校准。

## 5. 程序功能与状态机

### 5.1 五种状态

| 状态 | 主要行为 |
| --- | --- |
| IDLE | 等待命令，可启动采集、回放或清除 |
| CAPTURING | 获取完整段，写入 NAND，处理段间隔与停止请求 |
| PLAYING | 读取已有段并经 RS485 分包发送，包间提供命令接收窗口 |
| FULL | 容量边界，拒绝继续采集，可查询、回放或清除 |
| ERROR | 保存故障上下文并保持命令服务；是否允许后续动作由命令条件决定 |

主循环使用轮询状态机，SPI RX FIFO 和 Timer0 使用中断。采样与 NAND 保存分阶段进行，不是 DMA 连续采集，也不保证保存期间无采样缺口。

### 5.2 全部控制命令

控制命令为大小写敏感的 ASCII，不要求换行作为结束符。旧命令使用4字节滑动窗口匹配；带参数启动命令固定为12字节。每次接收服务最多处理32字节；接收异常或溢出时复位 SCI 接收逻辑。

| 命令 | 功能和限制 |
| --- | --- |
| `CAPS` | 兼容启动命令；固定1000点、保存流程后额外等待1000 ms；返回 `ACK CAPS` 或对应错误 |
| `CAPTxxxxxxxx` | 参数化启动命令；`xxxxxxxx`为8位十六进制等待毫秒数，最小100 ms；完整校验后原子设置等待值并启动 |
| `STOP` | 请求停止采集或回放；若 A 段已写且 B 段尚待提交，则延迟到 pair 完成，反馈 `WARN CAP STOP DEFERRED`，完成后 `ACK STOP DONE` |
| `PLAY` | 从头回放已有有效段；采集/回放中拒绝；无数据返回 `ERR EMPTY` |
| `PSTP` | 仅停止回放；非回放状态返回 `ERR BAD_STATE` |
| `CLER` | 空闲类状态提交 NAND 日志清除请求，主循环执行；采集/回放中拒绝 |
| `STAT` | 输出状态、WAVES、NEXT、MAX、GEOM、当前LUN/BLOCK/PAGE、POINTS、WAIT_MS和FAIL |
| `NAND` | 输出总块、好块、坏块、OOB坏块、运行期坏块、未知块、读取失败和健康比例；采集/回放中拒绝 |

`CLER` 是实际擦除操作。它清除日志区，保留起始前4个块，并执行坏块处理。`NAND` 健康查询中的 `HEALTH_BP` 使用万分比尺度。状态数值主要以十六进制文本输出。

### 5.3 ADS1278 采集

- 硬件一帧为8通道 × 24位，共192位，即12个16-bit字。
- 当前 `ADS1278_CHANNEL_GROUP=0`，保留前4通道；每个存储点为6字、12字节。
- 每段1000个点，共6000字、12000字节。
- GPIO50 DRDY 低电平触发一次采样泵；软件锁存防止同一次低电平重复发起。
- SPI 写入12个零字生成读取时钟，FIFO收到12字后触发中断；读取全部硬件帧，仅保存选定6字。
- 每次启动采样时丢弃首个硬件帧，随后填充段缓冲，满段设置 `FlagDatRdy`。
- 同步等待低电平、等待高电平及无数据进展均有标称1000 ms超时和轮询次数上限。
- 参数化等待值的含义是：采集、NAND保存和校验流程成功返回后，再完整等待指定毫秒数；它不是ADC采样率。上位机默认100 ms，兼容命令`CAPS`固定使用1000 ms。
- 不足完整段的数据不按完整日志段保存；配对中途 STOP 的特殊处理用于尽量完成提交。
- `StopSampling()` 停止软件采样与RX中断，不直接把 nSYNC 拉低；nSYNC 在清除、部分故障和容量满等路径另行控制。

### 5.4 NAND 映射和日志格式

NAND 访问地址来自外部 `nand_hw_if.h`，是 C28x 地址空间中的映射地址：

| 地址 | 用途 |
| --- | --- |
| `0x200000` | 数据端口 |
| `0x220000` | 命令端口，XA17/CLE |
| `0x240000` | 地址端口，XA18/ALE |

当前几何检查要求：主区8192字节/页、OOB448字节/页、128页/块、4096块/LUN、1个LUN、地址周期字段0x23。日志从 LUN0、物理块4对应的日志区开始，通过好块映射跳过坏块。

每两个段组成一个 pair，占3个物理页：

| 页 | 布局，单位为16-bit字 |
| --- | --- |
| 页0 | A段前4096字 |
| 页1 | B段前4096字 |
| 页2 | A尾部1904字 + A commit 21字 + B尾部1904字 + B commit 21字 + 剩余246字擦除态填充 |

每块可放42个pair，即84段，块内最后2页不用于完整pair。commit版本为5，包含魔数、有效标志、段序号、点数、帧字数、总字数、包数、间隔、wave ID、通道组、数据CRC和头CRC。

A段尾部先暂存在RAM，B段完成时一起写尾页。尾页成功后两个段才具备完整持久化记录；`g_wave_count` 在运行期逐段递增，并不保证每次递增都意味着该pair已经持久化。

启动扫描按pair检查commit和非空页，识别未完成的孤立pair，避免直接覆盖已写页，并报告 `WARN NAND SCAN HOLES`。首次遇到整个pair全擦除态会终止扫描。读取失败会保存故障并使用已扫描边界返回，不应把启动成功文本理解为“所有存储介质都已完整校验”。

### 5.5 回放与数据协议

回放读取commit和段数据，组合为每包最多16个点。每点4通道，每通道3字节；1000点正常分成63包，最后一包8点。

波形帧：

| 部分 | 内容 |
| --- | --- |
| 8字节包头 | A5 5A、版本01、类型03、16-bit包序号、16-bit载荷长度 |
| 36字节固定载荷 | 段号、wave ID、包索引/包数、总字数、总点数、起始点号、本包点数、通道数、每通道字节数、段CRC、保留字段 |
| 波形载荷 | 最多16 × 4 × 3 = 192字节 |
| 2字节包CRC | 初值FFFF、多项式1021，覆盖包CRC之前的全部字节 |

满包238字节，包序号在C000～FFFF间循环，多字节数值采用高字节在前。文本回复和二进制波形复用同一个SCI-B/RS485通道，上位机需区分两种输出。

每包结束进入标称20 ms接收窗口，按标称100 µs周期检查停止命令。回放边读取边发送，整段CRC在段末检查；因此CRC失败时该段可能已有数据发出。恢复模式开启，损坏段被跳过并汇总 `WARN PLAY SKIPPED`，正常结束发送 `ACK PLAY DONE`。

## 6. 异常处理与需要注意的实现现状

| 项目 | 当前实际行为 |
| --- | --- |
| NAND就绪等待 | 通过NAND状态命令轮询，不读GPIO34；有标称1000 ms及循环次数限制 |
| NAND编程完成 | Page/Spare Program先等待就绪，再读取最终状态 |
| 坏块处理 | 结合OOB标记、RAM运行期bitmap和逻辑好块映射；擦除失败有重试、坏块登记和重映射 |
| 写后全段校验 | `VerifySegmentData()` 当前直接返回成功，不执行读回；不能宣称每段写入均已逐字验证 |
| 严格发送比对 | `NAND_STRICT_VERIFY_ENABLE=0`，相关RAM比对关闭；回放段CRC仍会计算 |
| GPIO51写保护 | 默认释放；`PLATFORM_Close()` 不恢复写保护，拉低接口在当前主业务中未使用 |
| GPIO11错误指示 | 接口存在，但当前主流程未实现所有错误自动置高 |
| 发送等待 | 文本发送存在轮询上限，`UART485.C` 波形字节发送和TXEMPTY等待仍为无超时循环 |
| 标称容量 | `Log_MaxSegments()` 按块数给出上界，没有直接扣除全部坏块；实际可映射容量受坏块影响 |
| 时钟命名 | `CPU_FRQ_150MHZ` 是当前选择的编译分支名称，不代表实际150 MHz；PLL、Timer0与CPU_RATE按90 MHz意图配置 |
| GPIO高8位 | 已配置不等于承载有效NAND字节数据；停止配置前需核对硬件 |
| 固定方向脚 | GPIO47/81维持低电平是有意义的静态使用，不应仅因没有切换就视为完全未使用 |

本次报告记录上述行为，不对协议、总线宽度、异常策略或采样逻辑做额外修改。

## 7. 构建、依赖和验证状态

当前工程仍依赖外部TI支持目录及定制NAND头文件。构建脚本默认路径：

- 编译器：`C:/ti/ccs2020/ccs/tools/compiler/ti-cgt-c2000_22.6.2.LTS`。
- 设备支持：`C:/ti/c2000/C2000Ware_5_04_00_00/device_support/test/f2833x/f2833x`。
- 关键外部头文件：`DSP28x_Project.h`、`DSP2833x_Examples.h`、`nand_MT29F_lld.h`、`nand_hw_if.h`、`common.h`。

构建和检查：

~~~powershell
./tools/build_firmware.ps1 -Target RAM
./tools/build_firmware.ps1 -Target Flash
python tools/check_board_pins.py
~~~

可通过 `-CompilerRoot` 和 `-DeviceRoot` 指定安装位置。项目定制NAND头文件必须存在，不能只替换为不含这些文件的标准TI目录。

上一轮已用TI 22.6.2.LTS全量编译20个C/汇编单元，RAM与Flash均链接成功，对应产物位于 `build/board_RAM/firmware.out`、`build/board_Flash/firmware.out`。当时两种构建均有数学补充库COFF变体缺失和非默认 `code_start` 入口警告。

本轮仅删除旧Markdown并生成报告，重新执行GPIO静态检查，同时核对源码、脚本和工程配置哈希未变；不将上一轮构建结果表述为本轮重新编译。历史 `Debug/` 文件未更新，不应直接复用其旧makefile或固件。CCS中需刷新并Clean/Rebuild，且检查原有 `INSTALLROOT_*` 相对路径。

尚未完成上板验证。建议依次验证冷启动GPIO电平、SCI-B命令、DRDY/SCLK数据、完整pair保存与断电恢复、回放CRC和STOP行为，再确认未配置管脚及高8位数据线的实际接线。

## 8. 文档清理记录

删除范围包括工程根目录，以及 `docs/`、`logs/`、`src/`、`tools/`、`temporary/`、`build/` 等子目录中的全部44个旧Markdown文件。工程内最终只保留本报告 `GPIO_AND_PROGRAM_REPORT.md`。

现存源码备份 `logs/pin_cleanup_before_20260916.zip` 和上一轮差异 `logs/pin_cleanup_20260916.diff` 属于历史记录，不是当前管脚配置来源。压缩包内封存的历史文档未改写；其内容不计入文件系统中的Markdown文件数量。

## 9. CCS 重复符号链接错误修复（2026-09-16）

后续构建日志中，CCS 同时链接了 Debug 对象、`build/board_RAM/*.obj` 和 `build/board_Flash/*.obj`，引发 `_ADC_cal`、`code_start`、`_CpuTimer0` 等大量重复定义。原因是此前新增独立验证构建目录时，未同步在 CCS 中排除该目录；`.gitignore` 不控制 CCS 构建输入。

修复内容：

- `.cproject` 的源码入口排除项由 `F28335.cmd` 改为 `F28335.cmd|build`，整个 `build/` 子树不参加 CCS 构建；`src/app/` 和 `src/bsp/` 仍正常参加编译。
- `tools/build_firmware.ps1` 在生成对象文件前检查各配置的排除项；发现根源码入口没有排除 `build`，或显式把 `build` 子树作为源码入口时停止，防止重复引入验证对象。
- 固件业务源码、GPIO、协议和链接内存布局均未修改。

验证结果：当前工作目录的 RAM 固件全量编译链接通过，保留原有两项链接警告；GPIO 静态检查通过；临时工程副本移除排除项后，脚本按预期在编译前拒绝执行。CCS 无界面启动未在等待期间返回帮助输出，已结束本次验证进程，因此尚未用 CCS 自动生成的新 makefile 完成构建验证。

用户日志对应的工程路径为 `C:/ti/c2000/C2000Ware_5_04_00_00/device_support/test/f2833x/f2833x/newexamples/spi_loopback_interrupts_test_V7.65`，与当前修改的 `D:/rock/spi_loopback_interrupts_test_V7.65` 不同。本次未发现前一路径的目录，无法直接同步。实际使用时须将修复后的 `.cproject` 和构建脚本同步至该工程，关闭/重新打开工程或重新导入配置，执行 Clean/Rebuild。新链接命令中应不再出现 `../build/board_RAM/` 或 `../build/board_Flash/` 对象。
