# V3 单板最终保留版：1123，逐段温压写入 NAND

- **源码版本**：2026-11-23，提交 [38af813](https://github.com/codemaster1st/RockSensor/commit/38af813)。
- **这版解决什么**：把每段波形对应的温度 ADC 原始值与电池电压等元数据写进 NAND。回放时通过 SEGTV 返回给上位机。它不是逐采样点记录温度，也不是待机连续记录。
- **与 1109 的区别**：1109 支持实时查看温压，但不随波形逐段存入 NAND。1109 原始历史提交保留备查，不再单独复制一份源码。
- **与 1127 的关系**：1127 是现有发布标签，指向同一 1123 源码提交，不是另一轮功能开发。
- **不含双板同步采集**。

入口：[DSP 源码与 CCS 工作区](https://github.com/codemaster1st/RockSensor/tree/38af813f251844166bf870aba5e97e2bbccf5fbd/RockSensor_DSP) · [上位机源码](https://github.com/codemaster1st/RockSensor/tree/38af813f251844166bf870aba5e97e2bbccf5fbd/RockSensor_PC) · [现有 1127 发布](https://github.com/codemaster1st/RockSensor/releases/tag/v1127)