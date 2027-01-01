# IC-705 Fusion P2.6 · 中英双语 SD 开发版

从这里开始。此目录保留了 ShackBox 的上游文档，开发版的安装范围、操作步骤和验证方法以以下资料为准。

| 用途 | 文件 |
|---|---|
| 已有可用的 ShackBox 卡，想了解更新、原厂启动和恢复 | [操作与实机验收](firmware/docs/FUSION-P2.zh.md) |
| 使用 QUICK、APRS、离线制图和双向 iGate | [使用说明](firmware/docs/FUSION-APRS.zh.md) |
| 准备卫星星历和下行频率表 | [卫星接收资料工具](firmware/docs/FUSION-SAT.zh.md) |
| 查 28 种 SSTV 的 VIS、分辨率、时长、发射限时和独立软件互测 | [逐制式数据](firmware/docs/FUSION-SSTV-28.csv) |
| 编译卡上程序、跑仿真与端到端测试 | [开发与验证](firmware/docs/FUSION-BUILD.zh.md) |
| 了解原始项目和许可 | [上游 README](README.md) · [主仓库许可](LICENSE) · [固件许可](firmware/LICENSE) · [第三方声明](firmware/THIRD_PARTY_NOTICES.txt) |

本分支以 [ShackBox ea29bfb5](https://github.com/bwattendorf/ShackBox/tree/ea29bfb51d4a030956f44b8b4005d5f9e6f81801) 为基线。P2.6 是面向已有 SD 启动能力的 IC-705 的开发版。开机菜单运行于 APP.BIN，必须先完成 SD 引导。选择原厂后确认关机，须再按住 POWER 至少半秒开机。不会改写原厂系统。

本版增加 APRS 来信弹窗、主页未读箭头、协议回执、自动重发、发件箱和可选的双向 iGate。射频转发、自动 ACK 和发射默认不授权。首次使用请保持接收状态。

- SD 启动已可用的机器才可更新。此包不含 Icom 固件、原厂更新包或 FPGA 镜像。
- 完整卡程序含有禁止商用的组件。见 [许可清单](firmware/docs/LICENSES.md)。
- 电脑测试不代表实机验收。关机充电、无线传图、射频互通和长时间稳定性仍待验证。
