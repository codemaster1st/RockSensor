# GPIO80 → GPIO8 迁移及 PCB 流程核查

日期：2026-09-16。工程：`D:\rock\spi_loopback_interrupts_test_V7.66_for_new`。

## 1. 结论与范围

已完成 GPIO80 的 U23 RS485 方向控制功能向 GPIO8 的迁移。GPIO8 使用普通 GPIO 模式，输出低为接收、高为发送；PCB 网名 PWM5A 不代表本应用需要启用 ePWM5A。

参考当前 `PCB/Copy of DSP_ADS1278_BOT20250905-1.pdf`（第1页原理图、第2页BOM）及 `PCB/b6c9c1d5af42b0a942152f5784f6f694.png` 中“U23 REDE改为PWM5A”标注。用户提供的带多层下划线目录路径不存在，以上为项目内实际找到的参考文件。

在 U23 旧 XA18 支路已断开、PWM5A 接至 U23 的 /RE+DE 公共节点、R79 保持不装的条件下，迁移后的方向控制与改线要求一致。SCI-B、ADC SPI、NAND 主要接口在静态核查中与图纸对应。通信极性及正常收发顺序合理，但不能据此认定整机已经通过实测。其他流程仅检查，未修改原理图、协议、采集或 NAND 实现。

## 2. GPIO80 原功能与实际改动

原 GPIO80 由 `Board_InitPins()` 配为普通输出，先清零锁存器再使能输出。`BOARD_RS485_TX/RX` 控制该引脚，使用者包括：

- `src/app/rs485_wave.c`：启动消息、命令反馈、状态和错误文本发送，以及回放接收窗口的方向切换。
- `UART485.C`：波形包 `SEND_DATA_PACKET()` 和 `scib_msg()` 的方向切换。
- `src/app/playback.c`：通过 `AppRs485RxMode()` 进入包间接收窗口。

当前业务未使用 GPIO80 产生 PWM、采样触发或中断。

| 项目 | 迁移前 | 迁移后 |
| --- | --- | --- |
| 输出置高 | GPCSET.GPIO80 | GPASET.GPIO8 |
| 输出清零 | GPCCLEAR.GPIO80 | GPACLEAR.GPIO8 |
| MUX | GPCMUX2.GPIO80=0 | GPAMUX1.GPIO8=0 |
| 输出方向 | GPCDIR.GPIO80=1 | GPADIR.GPIO8=1 |
| 内部上拉 | GPCPUD.GPIO80=0 | GPAPUD.GPIO8=0 |
| 初始化电平 | 先置低，再使能输出 | 保持相同顺序 |

源码改动集中于 `src/bsp/board.c`、`src/bsp/board.h`；两个发送模块通过公共宏自动使用新引脚，无需改动调用逻辑。原 GPIO80 不再由应用配置或读写，也未被分配新的用途。GPIO8 在迁移前未被当前应用占用，没有发现运行期 ePWM5A 复用覆盖。

同步更新 `tools/check_board_pins.py`，检查 GPIO8 方向、端口 A 的 SET/CLEAR、先低后输出顺序和有效源码中是否残留 GPIO80；同步更新总报告。

## 3. U23 接线核对

| 信号 | 原理图及修改要求 | 当前实现 |
| --- | --- | --- |
| DSP → U23 D，4脚 | SCITXDB 经 R139 | GPIO18，MUX=2，SCI-B TX |
| U23 R，1脚 → DSP | SCIRXDB 经 R135 | GPIO19，MUX=2，SCI-B RX，异步输入 |
| U23 /RE，2脚；DE，3脚 | 两脚相连，经 R203 接控制信号；R302 为10k下拉 | 改由 GPIO8 输出控制 |
| 新控制信号 | PWM5A | DSP GPIO8/EPWM5A，封装第17脚，MUX=0 |
| 总线端 | U23 A=6脚、B=7脚 | RS485_A2/B2，对应 P3 的8脚/3脚 |

SN65HVD11 的 DE 为高有效，/RE 为低有效。图中把 DE 写成 `DE_n` 不应解读为低有效：公共节点高时发送器开启、接收器关闭；低时发送器关闭、接收器开启。代码极性与此一致。

需要按改线落实的两项硬件条件：

1. 原 PDF 的 U23 方向控制并非接 GPIO80，而是由 XA18 经 R203 接入；XA18 是 GPIO30，同时经 R75 接 NAND ALE。改接 GPIO8 必须切离 U23 的旧 XA18 支路，不能直接把 GPIO8 与 XA18 并接。GPIO30 到 NAND 的连接仍有用途。
2. PWM5A 在原图另经 R79 接 NAND ALE，但 R79 标为 NC，BOM 也列为 NC。该电阻必须保持不装/开路，否则 GPIO8 与 GPIO30 可能通过电阻网络相互驱动，方向切换还会影响 NAND 地址锁存。

本次依据用户说明将新接线视为目标；没有实物连通性测量，无法确认上述改线和装配已实际完成。

## 4. 收发流程检查（未修改）

- 启动：先将方向锁存器置低，再配置 GPIO8 输出，然后初始化 SCI-B。初始化完成后处于接收模式。
- 文本：`AppSendByteRs485()` 置发送方向，等待5微秒，等待 TXRDY，写入一个字节，等待 TXEMPTY，再延时20微秒并恢复接收。正常路径极性和顺序合理；超时路径也恢复接收。
- 文本逐字节切换方向，而不是整条消息保持发送。总线应由主机等待完整应答后再发下一条命令；这属于现有协议行为。
- 波形包：`SEND_DATA_PACKET()` 在整包之前置高，逐字节发送并执行原有字节间隔，末尾等待 TXEMPTY 后置低。包间回放模块主动进入约20毫秒接收窗口并轮询命令。
- 数据包及 `scib_msg()` 路径没有文本路径的显式5微秒发送器建立延时，也没有发送等待超时。是否有足够建立时间、异常时是否持续占用总线，应在硬件验证中关注；本次未更改。
- SCI 已启用 FIFO，发送路径仍使用 TXRDY/TXEMPTY，未显式检查 TXFFST。这里只确认代码中的控制次序，未通过波形证明各种 FIFO 负载下均无丢字节或末字节截断。
- SCI-B 在图纸30 MHz晶振及当前PLL配置下约为117187.5 bit/s，比115200高约1.73%。应核实主机容差和实际波形，不能把该配置称为精确115200。

## 5. 其他主要接口及启动流程（仅检查）

| 接口 | 图纸连接及当前配置 | 核查结论 |
| --- | --- | --- |
| ADC DRDY | EQEP1A/GPIO50 经 R118 到 U12 /DRDY | 输入轮询对应 |
| ADC /SYNC | SPICSA/GPIO57 经 R110 到 U12 /SYNC | 普通GPIO控制对应；并非自动SPI片选 |
| ADC SCLK | SPICLKA/GPIO56 经 R107 | SPI-A主机时钟对应 |
| ADC DOUT1 | SPISOMIA/GPIO55 经 R122 | SPI-A接收对应 |
| ADC DIN | R64接地 | GPIO54输出的零字用于产生移位时钟，不是ADC寄存器命令 |
| ADC转换时钟 | DSP专用 XCLKOUT，第138脚，经 R71 接 U12 CLK | 外部 InitSysCtrl 和 Board_InitNandBus 都设置 CLKOFF=0、XTIMCLK=1、CLKMODE=1；不需要 GPIO58 复用 |
| ADC模式 | FORMAT[2:0]=001；MODE[1:0]=01；CLKDIV接高；PWDN1～4接高、5～8接低 | 程序读取12个16位字，保留前6字/前4通道，与固定通道位置的帧处理意图一致；实际数据顺序仍需实测 |
| NAND DQ0～7 | XD0～7，对应 GPIO79～72 | 页读写按8位有效数据拼接，与x8 NAND连接对应 |
| NAND CLE/ALE | GPIO31/XA17经R74；GPIO30/XA18经R75 | 命令0x220000、地址0x240000与设置对应 |
| NAND CE/WE | GPIO37/XZCS7经R68；GPIO38/XWE0经R87 | 总线复用及Zone7访问对应 |
| NAND RE | DSP专用 XRD，第149脚，经R65 | 专用读选通，不需要配置 GPIO36 |
| NAND WP | GPIO51/EQEP1B经R83，R84上拉 | 初始化拉高释放写保护，对应 |
| NAND R/B | READY/GPIO34经R61 | 当前不轮询该GPIO，且USEREADY=0；驱动使用状态读取和超时。未将其作为硬件READY握手 |
| 未用U31 | 方向接XA19/GPIO29，经R301，R149下拉 | GPIO29未输出，按图装配由外部下拉关闭发送；GPIO47/81的旧通道注释并不对应此板U31实际控制线 |

图纸 X1 为30 MHz。当前外部 TI 依赖 PLLCR=6、DIVSEL=2、LOSPCP=1，对应 SYSCLK=90 MHz、LSPCLK=45 MHz、XCLKOUT=22.5 MHz、SPI SCLK=11.25 MHz；MODE=01下采样率推算约43.945 kS/s。192位移位时间约17.07微秒，小于约22.76微秒采样周期，但尚未验证中断、轮询和命令反馈带来的额外开销。

启动顺序为系统时钟 → 板级引脚 → SCI-B → SPI/定时器/中断 → NAND初始化和日志扫描 → READY/错误提示 → 命令状态机。采集读取ADC、保存NAND和回放发送的接口关系没有发现因本次 GPIO8 迁移产生的新冲突。采集期间处理命令会执行阻塞文本发送，NAND保存与采集也是分阶段进行；这些既有行为不能视为无间断采样保证。

## 6. 验证与交付

- 更新后的引脚静态检查通过：33个配置GPIO，包含GPIO8方向及宏映射，有效应用源码无GPIO80残留。
- 使用现有 `tools/build_firmware.ps1` 和 TI C2000 22.6.2.LTS 完成 RAM、Flash 两种目标的全量编译链接，均成功。
- RAM输出：`build/board_RAM/firmware.out`；Flash输出：`build/board_Flash/firmware.out`。
- 两个目标均保留链接警告：fast supplement索引库对应的coff库未找到，以及入口使用code_start而非_c_int00。构建成功不等于已验证硬件运行。
- 修改前相关文件备份：`logs/gpio80_to_gpio8_before_20260916.zip`；变更差异：`logs/gpio80_to_gpio8_20260916.diff`。
- `Debug/syscfg` 和 `*.draft` 中的GPIO80属于历史生成文件/草稿，未改写；当前源码不调用旧pinmux初始化。本次固件由当前源码构建，不使用旧Debug固件。
- 未烧录、未进行板上收发、ADC波形或NAND保存/回放测试。下一步实测重点为 U23旧支路断开与R79开路、GPIO8方向电平、首末字节时序及基本命令/回放。
