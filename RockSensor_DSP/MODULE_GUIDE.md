# 固件模块阅读指南

本工程沿用0917已验证采集链，将原main.c中的应用职责迁入对应模块。此次只拆分文件和增加说明，DRDY轮询、SPI接收中断、NAND格式、ASCII命令及温压调度参数保持。

## 从这里开始阅读

1. main.c直接展示初始化顺序、主循环和IDLE、CAPTURING、PLAYING、FULL、ERROR的状态分发，先看整体流程。
2. src/app/app.c实现系统、外设、中断三个启动阶段和下载收尾；寄存器细节在这里或对应底层模块查看。
3. 根据要处理的功能，进入下表对应模块；共享状态及Watch名称在app_state.h中查找。

主循环不是固定周期任务。采集和下载接口可能一直执行到一段采集或一轮回放结束；其内部仍通过命令服务处理允许的停止请求。

| 文件或模块 | 主要职责 |
| --- | --- |
| main.c | 初始化调用顺序、主循环、命令处理入口及整机状态分发 |
| app.c和app.h | 系统/外设/中断启动阶段，以及下载后的接收与温压恢复 |
| app_state.c和app_state.h | 共享状态、计数器、采集缓冲及失败记录；保留原Watch符号名 |
| app_config.h | 应用参数与失败码，集中查找而不改变原参数值 |
| app_command.c | 接收命令、解析CAPT参数以及命令入口，采集时仅处理STOP |
| app_status.c | STAT状态及诊断输出，不承担底层收发时序 |
| app_capture.c | 采集启停、整段保存协调和保存后的等待 |
| ads1278_capture.c | DRDY轮询启动SPI，SPI接收中断向RAM搬运一帧 |
| app_storage.c | NAND启动、扫描、清空与恢复信息 |
| nand_log.c | NAND段元数据、CRC、成对提交及保存算法 |
| app_telemetry.c | 温压任务的低速调度和短TV报文组织 |
| tem_vol_detec.c | 内部ADC的A3温度原码与A5电压读取 |
| playback.c | 历史数据回放，以及完整段后的20 ms停止窗口 |
| rs485_wave.c和UART485.C | RS485方向、文本与二进制波形发送 |
| src/bsp/board.c和board.h | 管脚、NAND总线及LED辅助控制 |
| src/bsp/board_time.c和board_time.h | 原Timer0的1 ms计数与毫秒忙等待 |

## 三条主要执行路径

启动路径：main依次调用App_InitSystem、App_InitPeripherals、App_EnableInterrupts、AppTelemetry_Init、AppStorage_Init。先复位应用状态并初始化时钟和RAM函数，再配置管脚、串口、SPI及Timer0，然后安装中断向量并开放中断，最后初始化片内ADC与NAND并扫描已有记录。硬件初始化的实际语句顺序保持。

采集路径：CAPS或CAPT请求开始，等待ADS1278帧边界，经DRDY轮询启动SPI；接收中断保存数据，采满1000点后进行NAND保存，再执行原有等待窗口。LD1覆盖采集及保存阶段；LD2表示IDLE待机。当前NAND_STRICT_VERIFY_ENABLE为0，保存后的VerifySegmentData是保留接口，直接返回成功，不执行整段读回逐字校验；元数据检查及下载数据CRC核对另走各自路径。

下载停止路径：PLAY进入回放；每个1000点整段连续发送后，留20 ms接收PSTP或STOP。配套上位机先缓存停止请求，收到完整段后发送PSTP，并以本次ACK确认停止。退出回放后恢复接收及温压任务。

## 参数与关键约束

- CAPS采用固件默认1000 ms额外等待；CAPT可传入等待参数，最低100 ms。当前上位机默认传100 ms。
- 采集段为1000点，每帧保留4通道的24位数据，共6个16位字。g_pair_*表示两段数据拼为三页NAND的提交状态，不代表双板主从或同步采集。
- 温压约每秒更新，声纹采样停止后才执行；采集会话仅在保存后等待窗口的前段启动。原等待起点不变，温压耗时计入该窗口。
- ADC读取2 ms退出阈值、短报文上传10 ms期限，以及22 ms启动预算、20 ms发送预算、10 ms尾部余量，都属于已有保护规则。
- 不在DRDY轮询或SPI接收中断中增加NAND操作、片内ADC读取、长串口输出或延时；不要让STAT等长应答进入活动声纹采样阶段。
- UART_INTER_BYTE_DELAY_CYCLES的1000U表示延迟循环次数，不是1000微秒；PLAYBACK_SEGMENT_RX_GAP_MS的20U才是20毫秒。
- Delay_nMS占用CPU忙等待，依靠Timer0中断推进；中断关闭时不得调用。共享的中断标志、缓冲区长度及volatile属性应保持。

增加命令先看app_command；调整采集间隔或辅助任务预算先看app_config；调整硬件管脚先核对board.h和原理图。更改SPI热路径前，应重新检查每帧读取时序。

## 后续维护约定

main.c保留可直接阅读的启动顺序、主循环与状态分发，各功能细节继续保留在现有模块。读程序时按“main整体流程 -> 功能模块 -> 外设实现”查看；新增功能先放入已有职责对应的模块。

- 共享状态先查app_state.h的分组说明，确认中断与前台的写入、清除位置，再改使用处。AppState_Reset只用于启动；停止请求必须在对应业务收尾清理。
- 公开接口的头文件说明调用位置、是否阻塞、参数单位和失败返回。名称含Service不代表非阻塞，也不代表能在中断里调用。
- 主循环和中断共享的volatile变量仍遵守现有采集启停边界。volatile不保证32位读写原子性，也不提供互斥；后续若增加并发读写，需要单独设计一致性方案。
- 温压ADC缓存由温压模块维护，外部通过只读接口读取。一次失败保留上次成功值并更新标志，不能据此判断探头连接正确或温度已经标定。
- AppStorage_Init的驱动初始化最多尝试3次，后续日志扫描失败仍会重试；不能将这3次理解为整个启动流程已有统一超时。此处记录现有行为，后续若调整须独立评估。

### 常用参数查找

| 要调整的内容 | 所在位置 | 单位和注意事项 |
| --- | --- | --- |
| 默认/最小采集等待、CAPT参数期限 | src/app/app_config.h | ms；CAPT的8表示十六进制字符数 |
| 温压尝试周期、读取/发送预算、尾部余量 | src/app/app_config.h | ms；窗口预算与实际耗时应分别理解 |
| 内部ADC转换超时 | src/app/tem_vol_detec.h | ms；与调度层读取预算配合核对 |
| 电池分压换算 | src/app/tem_vol_detec.c | 10 kΩ/604 Ω、3.0 V名义ADC满量程；输出PWR侧mV |
| 温度摄氏度换算 | 配套上位机temperature_config.json | 固件上传A3原始码；R0、B值及实测激励电压由上位机使用 |
| 整段下载后的接收窗口 | src/app/playback.c | PLAYBACK_SEGMENT_RX_GAP_MS，20 ms/完整1000点段 |
| 串口字节间软件延迟 | UART485.C | UART_INTER_BYTE_DELAY_CYCLES，1000次循环，不能按微秒理解 |
| NAND恢复开关 | app_config.h及playback.c | 两处按各自模块生效，当前均开启 |

### 实板回归记录（待执行）

以下为人工验收步骤，不表示已完成实板验证。使用同一配套上位机，每轮先清空上位机本地波形缓存，并把下载结果另存到独立目录，避免旧段混入；这里清理的是PC缓存，不是清空NAND。

| 检查项 | 操作及应观察的结果 | 本轮状态 |
| --- | --- | --- |
| 上电与待机 | 完成初始化后LD2常亮；空闲查询STAT、NAND有正常回复 | 待实板确认 |
| 温压更新 | 待机时右下角持续更新；正常TV报文不反复刷文本框 | 待实板确认 |
| 最小间隔采集 | CAPT设置100 ms等待、每段1000点；检查段点数、波形及CRC，无新增长应答干扰 | 待实板确认 |
| 停止采集 | 按现有完整保存边界结束；回到IDLE，LD1熄灭、LD2亮，温压恢复 | 待实板确认 |
| 完整下载 | 同一NAND内容完整下载，确认点数、段号和CRC；下载期间暂停温压，结束后恢复 | 待实板确认 |
| 中途停止下载 | 在段内点击停止，完整接收该段后收到PSTP确认；回到IDLE并恢复温压 | 待实板确认 |

若软件构建通过但上述实板表现有异常，先记录状态、失败码和出现阶段，再与本轮备份比较。此次说明完善不承担新的双板同步或高温标定功能。

## 构建与回退

在工程根目录用PowerShell执行：

```powershell
.\tools\build_firmware.ps1 -Target RAM
.\tools\build_firmware.ps1 -Target Flash
```

输出分别位于build/board_RAM和build/board_Flash。CCS刷新工程后执行Clean和Build，使新增src文件进入生成的构建清单；不要直接沿用拆分前的Debug/sources.mk。新增.c文件应使用唯一文件名，并采用与当前目录相符的头文件相对路径。

本轮main流程展示调整前的快照位于build/main_flow_20261030/before，内含main、src、工程配置和构建输出。若回退本轮调整，应一并恢复main.c、src/app/app.c、src/app/app.h及阅读指南后重新构建，避免入口与接口版本不一致。

更早的整体模块拆分从10月29日启动，备份位于build/modular_20261029/before。回退那次整体拆分时应整体恢复备份中的main.c和src目录，不能仅覆盖main.c，否则会与拆分后模块产生重复定义。所有备份均留在已排除的build目录。

## 前两轮验证记录（历史）

以下分别对应20261030_modular1和20261030_structure_notes1；本轮main流程展示调整见文末及MAIN_FLOW_DELIVERY_20261030.json。

2026年10月30日完成软件验证：RAM与Flash各28个源文件构建通过，0警告0错误；两目标SPI接收中断各3010组等价对照通过。拆分前后的采集、命令限制、温压预算、整段20 ms停止窗口及8种调度场景通过；33个GPIO配置检查通过，ADCDATA及.ebss位置和大小保持。

已将验证后的RAM输出同步到Debug/F28335_ADS1278.out及对应.map。可在CCS加载该文件作实板复测；若在CCS重新编译，请先刷新工程，再Clean和Build，重新生成包含新增模块的构建清单。Flash输出在build/board_Flash/firmware.out。本轮未烧写或连接硬件，编译与行为验证不代替实板时序检查。详细记录见MODULAR_DELIVERY_20261030.json和build/modular_20261029/validation。

2026年10月30日另补共享变量、接口调用约束和参数单位说明；模块结构与执行语句保持。说明完善前的快照位于build/structure_stability_20261030/before，独立验证记录及结果见STRUCTURE_STABILITY_20261030.json。


说明完善后的42个工程源码/头文件核对通过：17个文件仅注释变化，执行代码、宏值、声明、工程配置及main.c保持。RAM/Flash各28源文件构建通过，0警告0错误，所检查的程序段及数据段布局相同；33个GPIO检查通过。新RAM输出与匹配的map已同步到Debug。当前仍待上表实板验收。

## main.c流程展示调整（2026-10-30）

main.c现为58行，直接保留五个初始化阶段、主循环和状态分发。原App_RunOnce的调度主体移至main循环；原App_Init拆为系统、外设、中断三个阶段，再由main继续调用原温压和NAND初始化。原寄存器操作及调用顺序保持。

下载收尾仍由ServicePlaybackAndResumeTelemetry统一执行，包含恢复接收、清停止标志和安排温压更新；采集、NAND、串口、温压的具体实现继续位于原模块。本轮不调整采集参数或通信协议，实板验收状态仍以上表为准。

本轮RAM与Flash各28源文件构建通过，0警告0错误；初始化展开语句、主循环调度及下载收尾核对保持；前后各8种调度场景通过，两目标链接SPI接收中断各3010组对照通过，33个GPIO检查通过。ADCDATA和.ebss布局保持；最新RAM输出与map已同步到Debug。未连接硬件或串口，未烧写。
