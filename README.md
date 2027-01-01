# IC-705 Fusion

**[固件转换与预览网站](https://bhthing.github.io/IC705-Fusion/)**　·　[电台交互体验](https://bhthing.github.io/IC705-Fusion/IC705-Fusion-P2.6-APRS.html)　·　[地图制作](https://bhthing.github.io/IC705-Fusion/IC705-Fusion-P2.6-Map.html)　·　[写卡校验](https://bhthing.github.io/IC705-Fusion/IC705-P2-Check.html)　·　[English](README.en.md)

**P2.6 开发版** · **Station Desk 1.2.7** · [版本记录](manuals/HISTORY.zh.md) · [发布复核](manuals/PUBLICATION.zh.md) · [贡献者](CONTRIBUTORS.md) · [全部发行包](https://github.com/BHThing/IC705-Fusion/releases)

IC-705 Fusion 是基于 ShackBox 和 Open705 开发的非官方中英双语 SD 卡固件，支持 APRS 消息与双向 iGate、离线地图、28 种 SSTV 制式、FT8/FT4、卫星跟踪及天气与传播查询。项目提供固件源码、Windows 安装与测试工具、离线转换工具和交互式界面预览。仅限非商业用途，适用于已具备兼容 SD 启动环境的 IC-705。

> [!IMPORTANT]
> 仅供已经能从兼容 ShackBox SD 卡启动的 IC-705 使用。**只有原厂 1.40 的机器请勿直接使用。** 本项目不提供 Icom 原厂 DAT、首次安装引导或 FPGA 镜像。请勿在原厂 Firmware Update 中选择 Fusion ZIP。请保留能启动的旧卡，初测保持发射关闭。

| 主页与未读提示 | APRS 来信弹窗 | 台站与离线底图 |
| :---: | :---: | :---: |
| ![模拟主页](docs/screens/IC705-Fusion-P2.6-Home.png) | ![模拟短消息](docs/screens/IC705-Fusion-P2.6-Incoming.png) | ![模拟地图](docs/screens/IC705-Fusion-P2.6-Map.png) |

上图来自 480 × 272 模拟器，呼号、位置和读数为演示数据。

## 从这里开始

| 你想做什么 | 该下载哪个文件 |
| --- | --- |
| 在 Windows 10 / 11 x64 上安装和测试 | [Station Desk 1.2.7 完整包 · 29.9 MiB](https://github.com/BHThing/IC705-Fusion/releases/download/p2.6/IC705-Station-Desk-Win64-v1.2.7.zip)，已含 P2.6 SD 包。解压即用，EXE 未签名 |
| 手动制作备用卡 | [P2.6 SD 包 · 19.6 MiB](https://github.com/BHThing/IC705-Fusion/releases/download/p2.6/IC705-Fusion-P2.6-SD.zip)，只需复制解压后的 `IC-705` 目录 |
| 离线转换、制图与可操作预览 | [完整离线网站 ZIP](https://raw.githubusercontent.com/BHThing/IC705-Fusion/refs/heads/downloads/P2.6/IC705-Fusion-P2.6-Web.zip)，解压后打开 `index.html`。也可下载 [独立转换器](https://raw.githubusercontent.com/BHThing/IC705-Fusion/refs/heads/downloads/P2.6/IC705-Fusion-P2.6-Converter.html) |
| 查阅源码和编译步骤 | [固件源码包](https://raw.githubusercontent.com/BHThing/IC705-Fusion/refs/heads/downloads/P2.6/IC705-Fusion-P2.6-Source.zip) · [Windows 源码包](https://raw.githubusercontent.com/BHThing/IC705-Fusion/refs/heads/downloads/P2.6/IC705-Station-Desk-Source-v1.2.7.zip) · [网站源码](docs/) |
| 校验下载内容 | [SHA256SUMS.txt](https://raw.githubusercontent.com/BHThing/IC705-Fusion/refs/heads/downloads/P2.6/SHA256SUMS.txt) · [浏览发行目录](https://github.com/BHThing/IC705-Fusion/tree/downloads/P2.6) |

[转换工具](https://bhthing.github.io/IC705-Fusion/#convert) 在浏览器本地验证和处理文件，能从完整包取出配套的 SD ZIP，也能在 SD 包和 [卡根目录包](https://raw.githubusercontent.com/BHThing/IC705-Fusion/refs/heads/downloads/P2.6/IC705-Fusion-P2.6-CardRoot.zip) 之间无损转换。它不会改变固件版本、重写电台或处理原厂 DAT。[使用说明与支持范围](tools/README.md)

GitHub 的 **Code → Download ZIP** 是项目源码。只需源码时，使用 `git clone --single-branch --branch main https://github.com/BHThing/IC705-Fusion.git` 可跳过单独的下载分支。

### 更新已有开发卡

1. **备份。** 正常关机后取卡，保留能启动的原卡，在可靠的单分区 FAT32 副本上更新。卡如果显示 RAW，请停用。不要把卡上的照片、设置、呼号或校准数据提交到 GitHub。
2. **写卡。** 将 Windows 完整包解压至电脑，保留程序旁的 `Fusion` 目录。在 Station Desk 中打开 **安装与恢复 → 安装 Fusion**，核对盘符、版本和备份。手动制作空白备用卡时，仅把解压后的 `IC-705` 文件夹放到卡根。正确路径为 `IC-705/BOOT.BIN`、`IC-705/APP.BIN` 和 `IC-705/APPS/SSTV.BIN`。
3. **回读。** 安全弹出后重新插回电脑，用 Station Desk 或离线校验页检查 **48/48**。请勿只换 `APP.BIN`，或混用不同版本的应用和语言文件。
4. **首次启动。** 关机插卡，断开 DC 与 USB，电池供电，轻点 POWER 松开。在选择页选 Fusion。第一次先试 FM 接收、中文菜单与返回键。
5. **回到原厂。** 关机后取出开发卡再开机。也可在兼容的标准引导上按说明长按 POWER 冷启动。此操作不重写机内闪存。还原上一版 SD 程序需要原卡或更新前的备份。

[详细操作与回退](radio/firmware/docs/FUSION-P2.zh.md) · [Windows 操作指南](station-desk/README.zh-CN.md) · [快速入门](manuals/START-HERE.txt) · [实机验收项目与记录](manuals/TEST-REPORT.zh-CN.md)

## 可以做什么

| 功能 | 入口与能力 | 当前边界 |
| --- | --- | --- |
| 主屏与旋钮 | 波段寄存器、F-INP 直接输入、多仪表、DUP 频差、MULTI、FIL 与 TWIN PBT | 以 [操作对照](radio/firmware/docs/FUSION-P23-CONTROLS.zh.md) 为准，未逐项完成原机对照 |
| APRS 与 iGate | FM → FUNCTION → 第 2 页 → APRS。QUICK 打开台站、地图、双向网关和短消息。支持来信弹窗、主页未读箭头、ACK、重发和发件箱 | 默认不授权转发。下行限符合条件的本地定向消息及回执。ACK 不代表已读，收发历史切换独立应用或重启后清空 |
| 图片与 SSTV | MENU → 图片。相册可选图、查看及删除，支持手机传图入口与 [28 种 SSTV 制式](radio/firmware/docs/FUSION-SSTV-28.csv) | SSTV 做过本地音频互测。ST-4001A/I 互通待实机验证。D-STAR 可记录原始数据、预览本地图，C4FM 有限实验接收，二者的图片发射均锁定 |
| FT8 / FT4 | MODE 右上角进入。支持 GPS 或满足质量要求的 NTP 时基、保存位置、手动坐标与自动通联流程 | 需显式开启相应权限，时钟或定位不符合要求时受限。请先做接收测试 |
| 卫星与地图 | [过境预报与下行多普勒跟踪](radio/firmware/docs/FUSION-SAT.zh.md)，离线 O7M 地图、平移缩放和台站定位 | 需更新 TLE 和下行表。跟踪只改变接收频率，无上行自动发射 |
| 天气与传播 | 天气、HF 以及 V/U 共用一个入口，波段页面显示条件色条。HF 使用 HAMQSL，V/U 参考 WSPR.live、PSK Reporter 等数据 | 需网络或有效缓存。颜色仅供参考，没有报告不代表无法通联 |
| 扩展与测试 | 42 个卡上应用，数字模式分组、应用缺失检查、Station Desk 一键补件、CI-V 监测、报告导出与版本核对 | 菜单中可见或已安装不代表每种制式已通过射频收发互通测试 |

**APRS 隐私与安全。** 建议先用本人呼号、留空验证码测试只读。APRS-IS 使用明文 TCP，附近订阅和信标可能公开坐标。使用双向 iGate 或自动发射前请查阅 [网关与短消息说明](radio/firmware/docs/FUSION-APRS.zh.md)，确认当地频率、执照和无人值守规定。

**实机验证。** 这里区分电脑仿真与电台实测。开机、射频、长帧稳定性、官方手机 App 和两种关机 DC 充电时序仍需实机验证。未确认橙灯、原厂电流、温升、满充停充及熄灯，见 [电源验证记录](radio/firmware/docs/FUSION-P23-POWER.md)。

## 源码与开发

| 目录 | 内容 |
| --- | --- |
| [radio](radio/FUSION-README-zh.md) | ARM 主程序、SHARC DSP、Rust 库、应用、模拟器与 [编译和测试说明](radio/firmware/docs/FUSION-BUILD.zh.md) |
| [station-desk](station-desk/BUILD.zh-CN.md) | Windows 10 / 11 x64 工具源码、资源、测试与 Go 构建命令 |
| [docs](docs/) | 在线与离线共用的网页、地图工具、校验器、图解和交互预览 |
| [tools](tools/) | 跨平台 ZIP 转换、版本指纹和验证脚本 |
| [manuals](manuals/) | 更新说明、测试报告、[48 项文件指纹](manuals/FUSION-SHA256.json) 与 [P2.5 → P2.6 变更表](manuals/IC705-Fusion-P2.5-to-P2.6.csv) |

开发时请使用对应版本的 Git 标签，避免跨版本复用构建缓存。新增功能应一并提交中英文可操作预览，覆盖桌面与触屏，说明仿真和实测范围。提交问题请附版本、操作路径、期望结果与实际结果，先移除设备序列号、地点、个人呼号、验证码、频率记录和照片。

## 贡献者

- **[BHThing](https://github.com/BHThing)** 负责项目维护、功能规划、IC-705 实机测试和版本发布。
- **[OpenAI Codex](https://github.com/codex)** 作为 AI 编程助手，参与固件、Station Desk 和网页工具的开发，协助编写测试和文档，并校验发布包。

## 来源与许可

基于 [ShackBox ea29bfb5](https://github.com/bwattendorf/ShackBox/tree/ea29bfb51d4a030956f44b8b4005d5f9e6f81801) 与 [Open705](https://github.com/va3bpf/Open705)。APRS 操作参考 [BI1BIF 的公开说明](https://github.com/BI1BIF/IC-705-Firmware/blob/main/docs/IC705_APRS.md)。地图数据使用时应署名 [© OpenStreetMap contributors](https://www.openstreetmap.org/copyright)。

**完整固件限非商业用途。** APP.BIN 含有带非商用条款的 OpenDMR 文件。Fusion 自有新增代码采用 MIT，codec2 采用 LGPL-2.1，其余组件依原许可。请阅读 [完整许可与再分发说明](LICENSE.md)。本项目与 Icom 无隶属关系，未经其授权或背书。
