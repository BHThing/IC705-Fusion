# P2.6 公开发布与复核

## 获取对应的文件

- [主分支](https://github.com/BHThing/IC705-Fusion) 保存源代码和当前说明。`p2.6` 标签用于重现此次发布。
- [downloads 分支](https://github.com/BHThing/IC705-Fusion/tree/downloads) 分开存放 `P2.6/` 和 `history/`。[P2.6 发布页](https://github.com/BHThing/IC705-Fusion/releases/tag/p2.6) 的 Windows 完整包和 SD 包直接从 Assets 下载。此分支提供两份原包的备用下载，以及其他工具、源码包与校验清单。GitHub 生成的 Source code ZIP 是源文件，不能直接写卡。
- [在线转换与预览](https://bhthing.github.io/IC705-Fusion/) 来自 `gh-pages` 分支。网页源码和所有离线资源对应主分支的 `docs/`。
- [旧版配套表](HISTORY.zh.md) 的每一行均列出相应的程序和源码标签。`history-p1-p2.5` 归档页底部的 Source code 只代表 P2.5，单个旧版请按表中标签获取。

只需要开发版代码时可以减少下载量。

```sh
git clone --single-branch --branch p2.6 --depth 1 https://github.com/BHThing/IC705-Fusion.git fusion-p26
cd fusion-p26
python3 tools/check_site.py
python3 tools/test_convert.py
```

## 构建与核对

1. 固件构建见 [FUSION-BUILD.zh.md](../radio/firmware/docs/FUSION-BUILD.zh.md)。版本日为 2026 年 12 月 31 日。重建时在首次编译前设置 `SOURCE_DATE_EPOCH=1798675200`，避免编译器内置日期改变主程序。常规开发勿将日期固定为旧版日期。
2. Windows 10 / 11 x64 程序用 Go 1.26.12 生成。请查看 [构建说明](../station-desk/BUILD.zh-CN.md)。本次运行了本机及 Windows 目标的 `go vet`、66 组本机测试，并比对重建 EXE 与 Windows 完整包中所附 EXE。
3. SD ZIP 的 SHA-256 是 `cbf66f3525e7b6cd4cadf09aca3ebf60bb9297f6a26b0f2fe0b9dbadd890a05a`。Windows ZIP 的 SHA-256 是 `c8ba30a4d4167e7021c9006cedf6bc8c8f5e94767481bc1bc125375bb7837892`。完整包所附 SD ZIP 与独立版本相同。
4. 新版和历史版 8 份原始 SD ZIP 各自核对 48 个文件。9 份含固件的 Windows ZIP 与对应 SD ZIP 核对一致。1.0.0 不包含固件。工具的指纹、脚本和测试方法见 [转换工具说明](../tools/README.md)。
5. 站点布局覆盖 320 至 1920 像素的 17 种宽度，中英文切换、主页、来信、地图、触屏和桌面布局已检查。两种离线包使用本机回环服务加载，然后关闭浏览器网络测试转换，未发送所选文件。模拟器不访问电台。
6. P2.6 ZIP 与历史 ZIP 分别提供 SHA-256 清单。Windows PowerShell 可使用 `Get-FileHash -Algorithm SHA256 .\文件名.zip`。清单不等同于发布者数字签名，程序未签名。

## 公开范围

完整固件限非商业用途。随附 [许可、组件来源与 FreeDV 重建说明](../LICENSE.md)。上游 SDK、系统依赖、工具链和制图数据按各自说明另行获取。没有随附原厂 DAT、首次安装引导、原厂 FPGA 镜像、私人密钥或实机备份。早期模拟日志和本机测试目录没有随历史包发布。

本次发布核对的是软件、文件、网页与模拟接口。未把模拟结果作为实机射频、充电、无线芯片或官方 App 兼容性证明。请一并阅读 [原开发测试记录](TEST-REPORT.zh-CN.md)。
