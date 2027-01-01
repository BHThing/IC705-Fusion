# IC-705 Fusion P2.5 · 中英双语 SD 开发版

从这里开始。此目录保留了 ShackBox 的上游文档，开发版的安装范围、操作步骤和验证方法以以下资料为准。

| 用途 | 文件 |
|---|---|
| 已有可用的 ShackBox 卡，想了解更新、原厂启动和恢复 | [操作与实机验收](firmware/docs/FUSION-P2.zh.md) |
| 使用 QUICK、APRS、离线制图和接收型 iGate | [使用说明](firmware/docs/FUSION-APRS.zh.md) |
| 准备卫星星历和下行频率表 | [卫星接收资料工具](firmware/docs/FUSION-SAT.zh.md) |
| 查 28 种 SSTV 的 VIS、分辨率、时长、发射限时和独立软件互测 | [逐制式数据](firmware/docs/FUSION-SSTV-28.csv) |
| 编译卡上程序、跑仿真与端到端测试 | [开发与验证](firmware/docs/FUSION-BUILD.zh.md) |
| 了解原始项目和许可 | [上游 README](README.md) · [主仓库许可](LICENSE) · [固件许可](firmware/LICENSE) · [第三方声明](firmware/THIRD_PARTY_NOTICES.txt) |

本分支以 [ShackBox ea29bfb5](https://github.com/bwattendorf/ShackBox/tree/ea29bfb51d4a030956f44b8b4005d5f9e6f81801) 为基线。P2.5 是面向已有 SD 启动能力的 IC-705 的开发版。开机菜单运行于 APP.BIN，必须先完成 SD 引导。选择原厂后确认关机，须再按住 POWER 至少半秒开机。不会改写原厂系统。

P2.1 将天气/传播、卫星和地图改为主程序中的页面，处理慢卡返回菜单时的语言恢复。GPS 位置页可保存一组当前位置，也可手动输入经纬度并切换定位来源。配套电脑工具为 Station Desk 1.2.1。

P2.2 在 FUNCTION 第 2 页恢复 DUP 方向、长按输入、ENT 保存，支持直接转 MULTI 或主旋钮调频差。主屏 MULTI 可调 1 kHz、存储信道、RIT 和发射微调。短点 FIL 轮换三档，长按进入可调带宽、形状和双 PBT 的接收滤波面板。CW-R 限随卡 DSP 接收。面板仿真与 ARM 输入回放见构建说明。

P2.5 在 FM 的 QUICK 与 FUNCTION 第 2 页提供 APRS 与 iGate。地图可离线拖动和缩放，接收型网关仅将允许的 RF 报文转发至 APRS-IS。默认关闭联网、公开位置和转发。

P2.4 新增室内时隙和卫星下行自动跟踪。详见 [时间和位置](firmware/docs/FUSION-P2.zh.md) 和 [台架测试](firmware/docs/FUSION-BUILD.zh.md)。

本版按日版手册检查了主页、MULTI、AF/RF/SQL、TWIN PBT、滤波器、双 VFO、仪表和频谱。增加双 PBT 即时通带图、四槽 EDGE、SCROLL、语音播报、手动及自动陷波、CW 辅助调谐和 D-STAR 数字静噪。参见[原厂手册操作对照](firmware/docs/FUSION-P23-CONTROLS.zh.md)，含仍有差别的功能。

关机后插 DC 使用真实硬件唤醒，已接 DC 关机则在结束运行充电、保存和关屏后尝试一次芯片复位。两者均依赖机内程序接管，不强制设置关机电流和橙灯。未确认特定机器上的接管、亮灯、充满停充或电流一致性。详见[电源实现和台架验收](firmware/docs/FUSION-P23-POWER.md)。

保留 P2 的中英文选择页、主频与仪表、3 槽波段寄存器、直接输入、数字语音分组、FT8/FT4 页签、天气/传播与双制式评级、卫星天空图、统一图片入口、相册和显示快捷面板。打开 `firmware/docs/FUSION-P2.zh.md` 查看具体使用方法。手机传图通过本地 WIT 测试。D-STAR 记录原始数据，C4FM 为特定格式的实验性接收，两者都没有开放图像射频发射。SSTV 保留单独确认和发射保护。新卡第一次开机默认中文，冷启动关闭发射。

**仅供开发验证。** 这是已有 ShackBox 的 SD 更新，不含 Icom 固件、首次安装包或 FPGA 比特流。纯原厂机请勿直接使用。SD 更新不会给原厂机增加启动能力。保留可用的旧卡和原厂启动路径。手机实测、实体电台冷启动、无线网络和射频发射均待逐台验证。请勿把此版当作可直接刷入任何地区机器的正式版。

下载的源码快照包含固件所用 codec2 1.3.0 源码，不附上游网站、网站上的旧版卡文件或首次安装引导目录。从对应 Git 标签或源码包即可开始开发。
