# 2026-09-17：V2 单板优化

针对采集漏点，SPI 中断按帧连续写入 6 个有效字，再更新一次 Offset。V7.69_for_new 留档 Flash 与 V7.68 Option1 Flash 的 SHA-256 相同。U23 的 RS485 收发方向在 V2 迁移时改为 GPIO8。9 月 17 日能确认修复代码与构建产物，不能当作实体 V2 复测通过的日期。

原工程：new_example\spi_loopback_interrupts_test_V7.69_for_new

归档内容：DSP 源码、CCS 工程设置与工作区。不含本地日志、构建产物、可执行文件、原理图和 TI 库二进制。查看代码可直接浏览；如需重编译，请使用匹配的 TI 工具链与库。本轮未重编译或烧录。

两份本地 Flash 构建产物共同的 SHA-256：4962B1B1C50FFF5A8A70440DC8295852BE6959E206D59D3F1D34F1B6F2ABECD9

## 配套上位机与完整归档

[PC/](PC/) 可直接浏览 0917 上位机源码。[RockSensor_V2_0917_complete.zip](RockSensor_V2_0917_complete.zip) 内有 DSP 工程、RAM/Flash、PC 源码/EXE/依赖及 27 份 0917 历史 CSV。压缩包中 DSP 是 10 月 23 日整理重编的 0917 同源版，不是本目录初次归档所引用的原 Option1 Flash 镜像；历史 CSV 不能作为 10 月重编版的实板验收。

ZIP SHA-256: 6970210484BE5107CA831D885083C3DED62F3AD7762940369DD979EBDB27C586
