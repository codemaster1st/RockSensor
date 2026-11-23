# 串口能触发电流变化、上位机无应答：排查记录

日期：2026-09-16。此次检查源码、工程配置、已有固件和参考手册，没有连接调试器或测量实板，未修改业务代码。

## 最新用户确认及本地操作说明

用户最新明确确认使用的是新out文件。因此后续按“板上已运行GPIO8新固件”排查，**不得根据本地Debug文件更新前的状态断言板上加载了旧版本**。下文旧固件分析仅是本地文件事实，不能作为本次故障的已确认根因。

在收到此澄清前，已经将本地旧 `Debug/F28335_ADS1278.out/.map` 备份至 `logs/debug_gpio80_firmware_before_sync_20260916.zip`，并用已构建的GPIO8 RAM固件同步更新这两个文件。复制后的Debug输出与 `build/board_RAM/firmware.out` 的SHA256一致，值为 `970CBCFFA7CED583D89C4475488B33BEECB08DE3F7D1F6417B82847DD123001E`。此操作没有向DSP下载程序，也不代表故障解决；下表描述同步前状态。

## 已确认的事实

### 1. 当前目录存在两代固件，旧固件确实操作 GPIO80

不是仅依据文件日期推测，而是对 `.out` 反汇编核实了两条发送路径的方向控制函数。

| 文件 | 修改时间 | 方向控制机器指令 |
| --- | --- | --- |
| `Debug/F28335_ADS1278.out` | 2026-08-06 22:02:57 | `AppRs485TxMode` 和 `scib_set_tx_mode` 均向 GPCSET 的 GPIO80 位写1；接收方向向 GPCCLEAR 的 GPIO80 位写1 |
| `build/board_Flash/firmware.out` | 2026-09-16 17:28:30 | 上述两函数均向 GPASET 的 GPIO8 位写1；接收方向向 GPACLEAR 的 GPIO8 位写1 |
| `build/board_RAM/firmware.out` | 2026-09-16 17:28:30 | 上一轮从迁移后的同一组源码成功构建，GPIO8静态检查通过 |

旧固件在 DP=0x1BF 时写偏移0x13、掩码0x0001（GPCSET高16位，GPIO80）；新Flash固件写偏移0x02、掩码0x0100（GPASET低16位，GPIO8）。旧接收写偏移0x15，新接收写偏移0x04。

若硬件已经把U23方向端改为GPIO8，而DSP仍运行旧固件，U23可以靠R302下拉保持接收，但旧程序拉高GPIO80不能开启U23发送器。这是能解释“可接收、无应答”的具体机制，**是否就是本次故障仍取决于实际加载的固件**。

CCS工程 `.cproject` 的输出名仍为 `F28335_ADS1278.out`，而独立构建脚本输出为 `build/board_RAM/firmware.out` 或 `build/board_Flash/firmware.out`。上次脚本构建不会替换旧Debug输出。不要把“修改了源码”当作“已经运行新固件”；RAM目标断电丢失，断电后运行哪份Flash内容也需分别确认。

### 2. 收到CAPS后，源码确实会尝试发反馈

`main.c` 的 `PushCommandByte()` 匹配4字节ASCII `CAPS` 后，先调用 `AppSendCommandFeedback(0)`，再调用 `HandleCommandCaps()`。后者按状态发送 `ACK CAPS`、`ERR GEOM`、`ERR FULL` 或 `ERR BUSY`。

`SCIB_TEXT_OUTPUT_ENABLE=0` 只屏蔽 `fputc/printf` 通道，**没有屏蔽上述反馈和ACK**，不是“完全无应答”的直接解释。

但 `AppSendStringRs485()` / `AppSendBytesRs485()` 没有检查 `AppSendByteRs485()` 的返回值。等待TXRDY或TXEMPTY超时后，字节发送返回0，上层仍继续，采集仍可能启动。电流变化也可能来自方向切换或其他活动，不能代替命令解析和发送成功的观测。

`CAPS` 是采集并保存命令，不是实时波形上传命令。波形包由 `PLAY` 回放路径发送；上位机若只显示波形而过滤文本，收到ACK也可能看起来没有数据。

### 3. 当前SCI-B发送器不是被配置关闭

`UART485.C`：SCICCR=0x0007（8数据位、无校验、1停止位）；SCICTL1=0x0023（RXENA=1、TXENA=1、SWRESET=1）；SCIFFTX=0xE040（发送/接收通道和TX FIFO已释放复位，FIFO已启用）；SCIHBAUD=0、SCILBAUD=0x2F。新Flash反汇编与这些写入一致。

GPIO18的复用为2，即SCITXDB；GPIO19复用为2，即SCIRXDB。GPIO8为普通输出，置高发送、置低接收。没有发现正常应用路径把GPIO8重新改为PWM或把SCI发送器永久关闭。

图纸30 MHz输入、PLL×6/2、LSPCLK=45 MHz时，实际波特率为 `45000000 / (8 × 48) = 117187.5`，相比115200高1.725%。单个位约8.533微秒，8N1一个字节约85.333微秒。该偏差需要实测核实；如果四字节命令能稳定解析，单纯波特率不匹配的优先级低于发送方向链路。

### 4. FIFO发送判断值得排查，但尚未证实为当前根因

当前启用了16级FIFO，但发送前使用TXRDY，发送结束仅使用TXEMPTY，没有显式检查TXFFST。TI官方F2833x SCI回显示例在FIFO模式下使用TXFFST等待。

TI手册SPRUI07第10.13.1节说明FIFO模式下写SCITXBUF是向TX FIFO排队；第10.14.2.5节将TXEMPTY定义为发送缓冲/移位寄存器空；第10.14.2.10节另用TXFFST表示FIFO中排队字节数。因此不能只凭当前TXEMPTY判断和编译成功证明FIFO排队及方向撤销完全可靠。

稳健的发送实现应使用FIFO状态控制入队，并在队列和移位发送均完成后释放DE，带有限超时。**本次没有在缺少波形和寄存器证据时把该风险认定为唯一原因，也没有修改发送逻辑。**

手册来源：<https://www.ti.com/lit/ug/sprui07/sprui07.pdf>。参考示例：`C:/ti/c2000/C2000Ware_5_04_00_00/device_support/f2833x/examples/sci_echoback/Example_2833xSci_Echoback.c`。

## 最短定位步骤

1. 在CCS确认实际加载文件完整路径。JTAG/RAM调试使用已生成的 `build/board_RAM/firmware.out`；要断电运行则需正确烧录并选择Flash启动。不要在未重新构建时加载现存旧 `Debug/F28335_ADS1278.out`。
2. 用可查看原始接收字节的串口工具，关闭仅显示波形/协议过滤，设置115200、8N1、无流控，发送一次ASCII `STAT`，不要连续自动发送。十六进制等价字节为 `53 54 41 54`。无需换行，优先不附加CR/LF，以减少主机仍在发送时板端开始应答的重叠。若适配器支持自定义波特率，可再用117187或117188作对照；最终以GPIO18位宽核实实际波特率。
3. 用示波器同时观察 GPIO8/U23方向端 与 GPIO18/U23 D，触发条件为GPIO8上升沿。保持CPU连续运行，避免在字节发送中单步暂停扰乱外设时序。

| 测点/现象 | 说明与下一步 |
| --- | --- |
| GPIO8（DSP17脚）始终不拉高 | 优先确认固件版本和程序是否执行发送函数；可能尚未解析STAT或卡在启动流程 |
| GPIO8拉高，U23的2、3脚不拉高 | GPIO8到U23的改线/R203路径不通、2/3脚未正确共接，或被旧支路拖住 |
| U23的2、3脚拉高，但D（4脚）无串行跳变 | 查GPIO18→R139→U23 D、GPIO18复用以及SCI等待状态 |
| DSP GPIO18有波形，U23的4脚没有 | TX连线/R139支路问题 |
| U23 D有波形且DE高，A/B无相应差分波形 | 查U23第8脚3.3V供电、第5脚地、芯片及总线短接/外部强驱动 |
| A/B有完整应答波形，但主机接收计数为0 | 查接入的通道、USB-RS485接收/自动方向、A/B极性和串口设置；P3本通道为A2=8脚、B2=3脚 |
| GPIO8在最后一个停止位之前拉低 | 可以直接支持“发送完成判断或方向保持时间错误”，再针对FIFO等待修复 |
| 主机收到原始字节但应用不显示 | 上位机文本过滤、编码或协议解析问题，而不是DSP完全未发送 |

U23的/RE（2脚）和DE（3脚）公共节点低时接收，高时发送。图纸把DE写成DE_n不改变SN65HVD11的实际有效电平。改线时U23旧XA18支路应断开，R79仍须保持NC，避免与NAND ALE互相驱动。

## 没有示波器时的CCS检查

- 在 `PushCommandByte()` 的 `CommandWindowEquals("STAT")` 成功分支设断点，确认是否真正识别命令。查看 `g_cmd_window[0..3]` 是否为 `S T A T`；该数组不是以0结尾的字符串，不要按字符串越界显示。
- 在 `AppSendByteRs485()` 的 `ScibRegs.SCITXBUF = ...` 处断下：这里已经拉高GPIO8，且发送前TXRDY等待已通过。检查 `GpioCtrlRegs.GPAMUX1.bit.GPIO8=0`、`GPADIR.GPIO8=1`、`GpioDataRegs.GPADAT.bit.GPIO8=1`；同时测U23的2/3脚应为高。若从未到此而进入超时返回，查看TXRDY及SCI复位/时钟。
- 观察 `ScibRegs.SCICTL1` 的TXENA/RXENA/SWRESET、`SCIFFTX` 的SCIRST/TXFIFOXRESET/SCIFFENA，以及TXFFST、TXRDY、TXEMPTY。SCIFFTX包含动态状态和清除位，不应要求运行时整个寄存器始终等于初始化常数。
- 若要确认确实开始采集，检查 `g_app_state`、`Offset`、`g_wave_count` 和 `g_fail_code`；电流变化无法区分正常采集、发送方向变化及异常状态。
- 不要在调试器中持续读取SCIRXBUF：读取可能消耗接收数据，干扰命令解析。需要观察接收寄存器时优先使用调试专用SCIRXEMU或在程序取出后的变量上断点。

## 当前结论

可确证的是：本地旧Debug固件控制GPIO80、新固件控制GPIO8；用户已澄清使用新out；CAPS有反馈路径，但发送失败会被上层忽略；当前串口参数和FIFO等待存在需要核实的条件。尚无运行寄存器或波形证据，不能断言故障已定位或修复。

按用户确认的新固件继续，优先取得发送STAT时“GPIO8是否拉高、U23第4脚是否出现串行波形”，以及DE是否覆盖完整停止位，即可显著缩小范围。
