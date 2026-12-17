# 0917 基线上位机

双击本目录 `run_app.bat`，启动原包中的 `dist_capture_interval_20260917/RockSensor/RockSensor.exe`。其整个目录必须一起保留。

配套固件目录：`D:\ti\ti\c2000\C2000Ware_5_04_00_00\device_support\test\f2833x\f2833x\new_example\spi_loopback_interrupts_0917_baseline_20261023`，首轮加载 `build/board_RAM/firmware.out`，使用 XDS200 并保持 RUNNING。完整测试步骤见固件目录的同名说明。

选择 COM15、115200、8N1。这版没有 HELLO 握手；“查询状态”直接发送大写 `STAT` 四字节，不附加换行。先在空闲状态查询 20 次，再以 1000 ms 额外等待进行短时间采集，停止后下载并保存 CSV。采集时不查询状态。

本目录来自用户的 `Rock_Sensor_1.zip`，保留配套源码、测试和 9 月 17 日原包 EXE。源码与 EXE 均未修改，启动批处理已改为使用此 EXE；省略了压缩包内其他年代的重复 dist、构建缓存、虚拟环境和旧下载数据。原文件/原包哈希见 `BASELINE_ARCHIVE_MANIFEST_20261023.json`。

`validation/` 保存协议和数据保存测试日志、EXE 离屏启动检查结果。离线测试 9 项通过，未连接 COM15，实板收发与采集尚待验证。
