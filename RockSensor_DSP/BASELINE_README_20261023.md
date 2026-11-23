# 0917 固件与配套上位机基线

目的：用用户选定的两个历史压缩包建立独立对照，先测 RS485 状态查询，再测采集、保存、下载。原包和 20261022 工程不覆盖。本次未连接 COM、未下载或烧写实板。

## 使用入口

- CCS 工作区：本目录的 `ADS1278.theia-workspace`。
- 工程/调试配置：`RockSensor_DSP_0917_Baseline_20261023 (XDS200)`。
- 首选 RAM 固件：`build/board_RAM/firmware.out`。
- `Debug/F28335_ADS1278.out` 已放入同一份新编译的 RAM 固件；原包旧 Debug 缓存保存在 `build/archive_debug_from_0917_zip/`。
- Flash 备份产物：`build/board_Flash/firmware.out`，初次对照测试先用 RAM。
- 配套上位机：`E:\岩石传感器\Rock_Sensor_1_0917_baseline_20261023\run_app.bat`。
- 上位机实际入口：该目录的 `dist_capture_interval_20260917/RockSensor/RockSensor.exe`，保持其整个目录一起使用。

## 版本及修改边界

固件来自 `spi_loopback_interrupts_0917.zip`，压缩包内部根目录实际名为 `spi_loopback_interrupts_test_V7.69_for_new`。上位机来自 `Rock_Sensor_1.zip`。包中普通 `dist` 是更早的打包版本，本次选用 9 月 17 日的采集间隔版。

上位机 `serial_worker.py`、`protocol.py`、`main_window.py`、`capture_page.py`、`data_store.py` 与固件包内 `temporary/Rock_Sensor_1_stage/upper_pc/` 保存副本逐字节一致。9 月 17 日 EXE 的协议、主窗口和采集页字节码与该配套副本吻合。各原文件和压缩包 SHA256 见 `BASELINE_ARCHIVE_MANIFEST_20261023.json`；上位机目录也有相同用途的清单。

业务源码保留原包内容，没有迁入 V3、温度、电池功能或新的 LED 行为。引脚已经符合当前板图：U23 方向 GPIO8（低接收、高发送），SCI-B TX GPIO18 / RX GPIO19，LD1 GPIO10 / LD2 GPIO11，DRDY GPIO50，SYNC GPIO57，因此无需改这些引脚。原版空闲时两灯可能熄灭，以串口状态和调试状态判断是否正常。

原包缺少外部公共 `common/headers` 依赖。本次从它原来引用的 DeviceRoot 固定一份到项目 `device_support/`，来源及逐文件哈希见其中 `source_manifest_20261023.json`。30 MHz 输入、PLL6、DIVSEL2、CPU_RATE11.111、LSPCLK45 MHz 与包内历史记录一致，保持原分频和 SCI BRR47；界面仍选 115200。增加本地 COFF 数学库，并整理唯一工程名、一个 XDS200 启动项、本地依赖宏及 linked 输出目录创建钩子。上位机仅修改启动批处理，使其运行原包对应 EXE。

## 最短测试顺序

1. 结束原调试会话，使用本工作区及 XDS200，加载上述 RAM 固件，运行到 C28xx 显示 RUNNING；测试时不设断点、不暂停。
2. 关闭其他占用 COM15 的上位机/串口工具，打开本次上位机，选择 COM15、115200、8N1。此版本不自动发送 HELLO。
3. 等待 NAND 初始化与恢复。启动完成可能输出 `READY_15H`；如果打开串口较晚，启动文本可能已经错过，直接点“查询状态”。这里发送的是大写 `STAT` 四字节，无需回车换行，预期返回 `STAT S=IDLE ...`。
4. 仅在 IDLE 时，间隔约 1 秒查询 20 次，记录发送/回复次数、RX/TX 和转换器指示。每次 STAT 对应 TX 增加 4 字节。保存日志，再进行采集测试。
5. 将额外等待设为 1000 ms，开始采集，运行约 3–5 秒后结束采集；确认回到 IDLE，再在“数据下载”页读取、查看四通道和保存 CSV。先测慢周期，再考虑降到 100 ms。
6. 若需对比另一固件，保持同一块板、COM15、转换器通道、线缆和电源条件；一次只换一项。旧基线稳定而新版异常，优先检查程序；两者都异常时继续定位接口、电平、时钟、初始化和收发，不单凭 LED 下结论。

## 原版测试边界

- 此旧版允许采集过程中执行 ASCII 查询，文本发送可能阻塞采样泵。因此采集时不点 STAT，不用自动查询；按“空闲查询 → 采集 → 停止 → 下载”分阶段测试。
- NAND 启动恢复存在重试循环，期间不服务串口。若始终无 READY/STAT，先检查是否停在 NAND 恢复，不能直接判定 RS485 损坏。
- 清空 NAND 不属于首轮测试步骤，本次未执行清空或改写存储格式。
- 原始 README、历史日志和 build 中的旧产物保留用于追溯；本说明列出的输出及 `build/baseline_validation_20261023/` 才是此次核验结果。

## 离线验证

- 重新构建 RAM 和 Flash，33 个 GPIO 的配置/所有权检查通过。
- 上位机原有协议与数据保存测试 9 项通过；原包对应 EXE 完成离屏启动检查，未打开串口。
- 这些检查不代表实板已通过；收发稳定性、采样数据和 CSV 完整性须按上述步骤验证。

重新构建：在本目录运行 `tools/build_firmware.ps1 -Target RAM` 或 `-Target Flash`，默认使用已固定的本地依赖。
