# 下载提速与整段停止 20261027

修订20261027_segment_stop1。请成套使用本轮固件与上位机，旧0917基线和上一个EXE均保留。

## 使用

1. CCS使用原项目，加载 `D:\ti\ti\c2000\C2000Ware_5_04_00_00\device_support\test\f2833x\f2833x\new_example\spi_loopback_interrupts_0917_battery_20261026\Debug\F28335_ADS1278.out` 并继续运行。该文件已同步本轮RAM构建；Flash文件为 `D:\ti\ti\c2000\C2000Ware_5_04_00_00\device_support\test\f2833x\f2833x\new_example\spi_loopback_interrupts_0917_battery_20261026\build\board_Flash\firmware.out`，本轮没有烧录。
2. 关闭旧上位机，双击 `E:\岩石传感器\Rock_Sensor_1_0917_battery_20261026\run_app.bat`。新窗口标题含“整段停止20261027”，启动 `E:\岩石传感器\Rock_Sensor_1_0917_battery_20261026\dist_segment_stop_20261027\RockSensor\RockSensor.exe`。
3. 开始下载后点击停止，只记录一个待停止请求；当前1000点整段继续接收，在段尾20 ms窗口内发送一次PSTP。收到本次应答后才确认停止。点击停止本身不保存CSV；仍按原保存按钮导出。
4. 750 ms未收到确认时显示“停止未确认”，继续接收，不自动重发。波形继续时可以再次请求；若只恢复温压、没有波形，关闭并重新打开串口后查询状态。

## 修改范围

- 固件去掉每包20 ms等待，完整段发送和NAND数据CRC检查通过后只开一个20 ms接收窗口，末段同样保留。段内不处理停止，窗口只接受PSTP/STOP。
- 字节节流1000U、SCI分频、ADS1278采集与中断、NAND保存、片内ADC及原采集100 ms间隔均保留。20U的U是无符号后缀，窗口单位为毫秒。
- 上位机read(1)后读取已到达的数据，增量检查完整段顺序/索引/CRC；通信线程在绘图前处理待停止请求。已过期边界不发送，普通下载中STAT/NAND等命令在本地拦截。
- 下载期间温压任务仍暂停；正常/手动/错误退出仍走原收尾，清停止标志并恢复温压。等待确认时不关闭接收。未新增NEXT、V3或自动轮询。

## 证据与边界

RAM和Flash各21源文件、0警告0错误；两目标各3010个SPI接收ISR行为用例与基线等价。整段窗口C仿真11场景、原16个采集与调度场景、新5个下载命令限制场景及温压收尾回归通过。上位机41项测试通过，7个冻结模块与源码一致，新EXE离屏启动4秒正常。

旧0/20 ms每包等待两批8份CSV文件逐字节一致，32000个通道值零差异，整段CRC重算8/8通过。把这些保存值重构为504帧离线重放，数据保持一致、段尾一次PSTP、ACK后TV继续到达。没有下载起止计时，不能报告实测倍数。

20 ms窗口命中率仍需实机测试。已验证的本机解析/发送逻辑不包含USB适配器和Windows调度抖动。混合流错误重同步、温度标定、高温器件资格仍属于原待办。

## 对照数据与报告

固定副本 `E:\岩石传感器\Rock_Sensor_1_0917_battery_20261026\reference_data_20261027` 下的packet_gap_0ms与packet_gap_20ms各8份；reference_manifest.json记录SHA256。这两组均是“每包”间隔，新固件是“每整段”20 ms。下次请从同一NAND记录重新下载，另存新目录，不清空或重新采集覆盖这批记录。

报告 `E:\岩石传感器\岩石声纹传感器_0917基线温压升级工作完成报告_20261027.docx` 已补入本轮内容，保留原6幅图；新停止功能的板上验收明确列为待测。

## 回退

固件原件位于 `D:\ti\ti\c2000\C2000Ware_5_04_00_00\device_support\test\f2833x\f2833x\new_example\spi_loopback_interrupts_0917_battery_20261026\build\backup_segment_stop_20261027`；上位机源码/入口/旧报告位于 `E:\岩石传感器\Rock_Sensor_1_0917_battery_20261026\backup_segment_stop_20261027`。旧EXE仍为dist_ui_fix_20261027。回退时固件与上位机成套恢复。
