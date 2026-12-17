# TickFix 版本

请先阅读 [本次烧录与检查说明](先读我.md)。该版已经在原双板工程中修正 Timer0 计数和延时，并在输出文件名中增加 TickFix。

# RockSensor · V3 主板与 V2 从板

本目录基于 2026-11-23 的单板 NAND 温压工程 38af813 独立开发。该版采用 U31 的 P3.7 / P3.2 作为板间通信，配合原 nSYNC、DGND。电脑串口仅连 V3。实际烧录和测试按 [双板烧录与同源测试](release/双板烧录与同源测试.md) 执行。

## 构建

Windows PowerShell 进入本目录，执行以下脚本。

~~~powershell
.\build_flash.ps1
~~~

脚本默认使用 D:/ti/ccs2020/ccs/tools/compiler/ti-cgt-c2000_22.6.2.LTS 和项目内 device_support。可在 RockSensor_DSP/tools/build_firmware.ps1 入口用 -CompilerRoot 指向同版本工具链，并用 -Board V2 或 -Board V3 选择单独构建。build_flash.ps1 会把两份 .out/.map 复制到 release。

- 两个目标共用源代码，分别定义 ROCK_V2 或 ROCK_V3。须且仅可选择一个角色。统一链接 F28335.cmd、DSP2833x_Headers_nonBIOS.cmd 和 Flash 启动分支。CCS 工程供浏览和调试使用，不要直接用旧的默认 Debug 配置生成烧录镜像。
- 用 Python 3.13 新建独立环境。上位机打包脚本带完整测试，若已有发布目录会写入独立的 rebuild 目录，避免删除历史下载文件。

~~~powershell
python -m venv .\RockSensor_PC\venv
.\RockSensor_PC\venv\Scripts\python.exe -m pip install -r .\RockSensor_PC\requirements-build.txt
.\RockSensor_PC\build_app.ps1
~~~

## 应用入口

| 文件 | 责任 |
|---|---|
| RockSensor_DSP/main.c | 两板初始化和前台调度 |
| RockSensor_DSP/src/app/app_capture.c | 主从握手、采集、停止、提交、应答和超时 |
| RockSensor_DSP/src/app/ads1278_capture.c | GPIO57 同步、GPIO50 eQEP 计数、Timer1 计时和 SPI FIFO 读取 |
| RockSensor_DSP/src/app/dual_packet.c、dual_link.c | U31 帧编码、校验、SCI-C 半双工收发 |
| RockSensor_DSP/src/app/nand_log.c | 原 A/B 结构、新增配对记录、重启扫描 |
| RockSensor_DSP/src/app/dual_download.c | V2 分块取数、数据校验和 V3 八通道上行 |
| RockSensor_PC/upper_pc/dual_data.py | 配对帧解析、整段校验、CSV 及正弦拟合 |
| RockSensor_PC/upper_pc/dual_page.py | 同步回放、选段、拟合统计和时差表 |
| RockSensor_PC/upper_pc/serial_worker.py | 单串口下载控制、停传窗口和后台组包 |

## 重跑验证

源码包附 checks/paired_fixture.bin，为仿真生成的两段测试数据。它来自真实固件组帧函数，没有实测含义。可使用 Zig 0.16 自带 clang 和 wasm-ld、Node.js 24 重建。按本机位置替换最后一个参数。

~~~powershell
python .\checks\build_sim.py D:\tools\zig\zig.exe
.\RockSensor_PC\venv\Scripts\python.exe .\checks\verify.py
~~~

仿真分别编译两板实际状态机、存取和配对及组帧代码，使用内存页及虚拟板间传输。另以模拟寄存器输入运行实际 ReadBurst 循环，检查帧序、异常及回绕。主机仿真未模拟 C28x 的精确周期、外设电气特性和实物 NAND 坏块。板上时钟、首帧、双板串口稳定性、写入和断电重启、同源输入时差仍须现场检验。
