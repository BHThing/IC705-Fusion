# IC-705 Fusion P2 · 中英双语 SD 开发版

从这里开始。此目录保留了 ShackBox 的上游文档，开发版的安装范围、操作步骤和验证方法以以下资料为准。

| 用途 | 文件 |
|---|---|
| 已有可用的 ShackBox 卡，想了解更新、原厂启动和恢复 | [操作与实机验收](firmware/docs/FUSION-P2.zh.md) |
| 准备卫星星历和下行频率表 | [卫星接收资料工具](firmware/docs/FUSION-SAT.zh.md) |
| 查 28 种 SSTV 的 VIS、分辨率、时长、发射限时和独立软件互测 | [逐制式数据](firmware/docs/FUSION-SSTV-28.csv) |
| 编译卡上程序、跑仿真与端到端测试 | [开发与验证](firmware/docs/FUSION-BUILD.zh.md) |
| 了解原始项目和许可 | [上游 README](README.md) · [主仓库许可](LICENSE) · [固件许可](firmware/LICENSE) · [第三方声明](firmware/THIRD_PARTY_NOTICES.txt) |

本分支以 [ShackBox ea29bfb5](https://github.com/bwattendorf/ShackBox/tree/ea29bfb51d4a030956f44b8b4005d5f9e6f81801) 为基线。P2 是面向已有 SD 启动能力的 IC-705 的开发版。开机菜单运行于 APP.BIN，必须先完成 SD 引导。选择原厂后确认关机，须再按住 POWER 至少半秒开机。不会改写原厂系统。

本次新增原生中英文选择页、主频与仪表、3 槽波段寄存器、直接输入、数字语音分组、FT8/FT4 页签、天气/传播与双制式评级、卫星天空图、统一图片入口、相册和显示快捷面板。打开 `firmware/docs/FUSION-P2.zh.md` 查看具体使用方法。手机传图通过本地 WIT 测试。D-STAR 记录原始数据，C4FM 为特定格式的实验性接收，两者都没有开放图像射频发射。SSTV 保留单独确认和发射保护。新卡第一次开机默认中文，冷启动关闭发射。

**仅供开发验证。** 这是已有 ShackBox 的 SD 更新，不含 Icom 固件、首次安装包或 FPGA 比特流。纯原厂机请勿直接使用。SD 更新不会给原厂机增加启动能力。保留可用的旧卡和原厂启动路径。手机实测、实体电台冷启动、无线网络和射频发射均待逐台验证。请勿把此版当作可直接刷入任何地区机器的正式版。

下载的源码快照包含固件所用 codec2 1.3.0 源码，不附上游网站、网站上的旧版卡文件或首次安装引导目录。从对应 Git 标签或源码包即可开始开发。
