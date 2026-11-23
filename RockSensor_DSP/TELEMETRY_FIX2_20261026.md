# 604 Ω分压与待机LED修复2（2026-10-26）

在当前 `0917_battery_20261026` 固件副本内完成。原0917基线保留。本次生产代码仅修改 `main.c`、`src/app/tem_vol_detec.c`、`src/app/tem_vol_detec.h`；上位机源码、EXE、启动器均保持原样。

## 本次行为

1. R303按10 kΩ、R304按实物76A对应的604 Ω换算。3 V ADC输入范围对应PWR满量程为52668.874 mV，取整系数52669；继续使用原有32位乘法与右移，不增加浮点、64位或运行时除法。
2. LD2（GPIO11）在初始化完成进入IDLE后常亮；离开IDLE进入采集或下载时熄灭，停止采集或下载回到IDLE后自动恢复。FULL/ERROR不显示为就绪。仅在外层主循环同步，没有在DRDY轮询、SPI中断或采样保存内部循环加入LED操作。
3. LD1（GPIO10）保持原逻辑：声纹采集、NAND保存与校验时亮，保存后的等待间隔及完成/失败退出时灭，因此连续分段采集时仍可看到闪烁。
4. 前序两项修复保留：正常TV报文只更新右下角；下载自然结束或手动停止后清理停止标志、恢复接收并重新安排温压更新。

本次电压仍代表D14/D15之后的PWR。没有加350 mV二极管压降补偿，也没有温度补偿。按之前原始码相同估算，旧显示21.35～21.36 V会变为约21.22～21.23 V；应与板端PWR对AGND实测值比较，不能要求它等于电源面板21.6 V。

## 使用与实板确认

- CCS项目仍为 `RockSensor_DSP_0917_Battery_20261026`，调试器仍选择XDS200。
- 重新加载RAM固件：`D:\ti\ti\c2000\C2000Ware_5_04_00_00\device_support\test\f2833x\f2833x\new_example\spi_loopback_interrupts_0917_battery_20261026\Debug\F28335_ADS1278.out`。加载后若停在main，继续运行；仅重新打开上位机不会更新板上固件。
- Flash输出：`D:\ti\ti\c2000\C2000Ware_5_04_00_00\device_support\test\f2833x\f2833x\new_example\spi_loopback_interrupts_0917_battery_20261026\build\board_Flash\firmware.out`。本轮只生成构建，没有烧录或下载到板卡。
- 上位机继续使用 `E:\岩石传感器\Rock_Sensor_1_0917_battery_20261026\run_app.bat`，仍指向 `dist_telemetry_fix_20261026/RockSensor/RockSensor.exe`，无需更换EXE。
- 待机确认LD2常亮；开始采集确认LD1在采集保存阶段亮、间隔灭；停止后LD2恢复。再确认手动停止下载后温压重新更新，日志不反复追加TV。
- RAM调试程序断电后需要重新加载。

## 验证与边界

- RAM、Flash各21个源文件构建，0错误、0警告。
- 两目标各3010个SPI接收中断行为等价用例通过；SPI、NAND、回放、GPIO配置、时钟源文件与原基线保持一致。
- 新旧main对比只有外层待机LED同步；原100 ms等待起点、22/20 ms预算、尾部10 ms余量、命令与停止处理未改。
- 当前真实ADC/UART函数的原生C测试通过：一次初始化、丢弃首转换后的平均、超时保留缓存、有限轮询退出、串口发送期限及恢复接收；新增全部4096个ADC码与独立精确电阻公式对比。
- 播放正常/STOP/PSTP/FULL/ERROR退出后恢复、1秒节流和100 ms等待预算原生C回归通过；33个GPIO配置检查通过。
- RAM数据区仍余3436个16位字；没有新增常驻数据。
- 以上是构建、源码、反汇编行为与模拟寄存器验证，不能替代实板LED、模拟精度、采集时序或高温可靠性测试。本轮未打开COM口、连接仿真器或烧录。

## 后续尚未完成

- 温度仍是ADCINA3原始码，未连接并标定温敏电阻；不能把ADC转换成功当作探头已连接，也尚无摄氏度换算、断线判定。
- 整板长期150 ℃以上的完整BOM、封装、温度等级和寿命核对尚未完成，当前软件修改不构成耐温验证。
- 二极管补偿或温度补偿尚未实现。
- 之前CRC/混合流重同步问题尚未单独修复，本轮没有修改原解析器，不能宣称CRC问题已解决。

## 回退与证据

旧源码、RAM/Flash输出和旧交付索引备份：`D:\ti\ti\c2000\C2000Ware_5_04_00_00\device_support\test\f2833x\f2833x\new_example\spi_loopback_interrupts_0917_battery_20261026\build\backup_divider_led_fix2_20261026`。备份位于CCS已排除的build目录，避免重复编译。

构建日志、源码差异、验证和哈希：`D:\ti\ti\c2000\C2000Ware_5_04_00_00\device_support\test\f2833x\f2833x\new_example\spi_loopback_interrupts_0917_battery_20261026\build\validation_20261026_fix2`。本轮交付索引为同目录根下 `TELEMETRY_FIX2_DELIVERY_20261026.json`；fix1文件保留为历史记录。
