# 构建和验证 Station Desk

程序采用 Go 标准库，界面文件和 P2.6 文件指纹编译进 EXE。本源代码不含原厂 DAT、P2.6 启动文件、开发卡镜像和用户的实机数据。随附 Go 许可见 Go-LICENSE.txt。

## Windows x64

安装 [Go 1.26.x](https://go.dev/dl/)，本次生成 EXE 使用 1.26.12。在包含 go.mod 的目录打开 PowerShell，执行以下命令。

```powershell
.\build.ps1
```

脚本运行 vet 和单元测试，输出 `dist\IC705-Station-Desk.exe`。缺少原始 P2.6 文件时，相关集成测试会显示 SKIP。需要完整测试时，给脚本传入随附 SD 包和本次 Windows 完整包的路径。始终用未编辑的原始包作为测试输入。指定 SourceSD 时，脚本核验包的指纹，并将它复制至 dist 下的 Fusion 子目录，单独 EXE 也可手动载入 P2.6 工作副本。

```powershell
.\build.ps1 -SourceSD 'D:\P2.6\IC705-Fusion-P2.6-SD.zip' -FullP2 'D:\P2.6\IC705-Station-Desk-Win64-v1.2.7.zip'
```

也可直接用下列命令构建。无需联网下载 Go 模块。PE 图标和版本资源已包含在 `desktop_windows_amd64.syso`，对应素材和清单在 winres，重制脚本 `scripts/resources.sh` 使用 Inkscape、ImageMagick、cpp 和 MinGW windres。

```powershell
$env:CGO_ENABLED='0'
$env:GOOS='windows'
$env:GOARCH='amd64'
$env:GOAMD64='v1'
go build -buildvcs=false -trimpath -ldflags '-s -w -H=windowsgui -buildid=' -o IC705-Station-Desk.exe .
Get-FileHash -Algorithm SHA256 -LiteralPath .\IC705-Station-Desk.exe
```

## Linux 开发机

非 Windows 构建只提供模拟环境，不会枚举真实串口或读卡器。浏览器测试脚本使用 Python 3、Playwright 和本机 Chromium。针对实际 P2.6 的集成测试需要另外提供 `SDZIP` / `FULLZIP`，二者只读。本次使用的 SD ZIP SHA-256 为 `cbf66f3525e7b6cd4cadf09aca3ebf60bb9297f6a26b0f2fe0b9dbadd890a05a`。

```bash
export SDZIP=/absolute/path/IC705-Fusion-P2.6-SD.zip
export FULLZIP=/absolute/path/IC705-Station-Desk-Win64-v1.2.7.zip
go vet ./...
GOOS=windows GOARCH=amd64 go vet ./...
go test -v -count=1 ./...
CGO_ENABLED=1 go test -v -count=1 -race -timeout=15m ./...
go build -o /tmp/stationdesk .
UI_ARTIFACTS=/tmp/desk-ui DESK_EXE=/tmp/stationdesk python3 tests/ui_flow.py
CGO_ENABLED=0 GOOS=windows GOARCH=amd64 go build -buildvcs=false -trimpath -ldflags='-s -w -H=windowsgui -buildid=' -o /tmp/IC705-Station-Desk.exe .
```

在 Linux 的隔离 Wine 目录中，可将 DESK_EXE 指向生成的 EXE 再跑一次浏览器流程。使用 wine64 的环境需支持 Win64，预先初始化一次空白 Wine 环境。串口仿真**只允许**在一次性 Wine 前缀执行，确认 COM73 和 COM74 未占用。脚本将它们临时绑定到自己新建的 PTY，操作结束后撤销。请勿在真实电台上运行 PTY 测试。Windows 单元测试若读取 SDZIP/FULLZIP，传给 Windows 测试进程的路径应换成 Wine 的 Windows 绝对路径。

```bash
GOOS=windows GOARCH=amd64 go test -c -o /tmp/desk.test.exe
WINEPREFIX=/absolute/path/to/isolated-wine python3 tests/wine_pty.py /tmp/desk.test.exe
```

## 代码入口

| 文件 | 责任 |
|---|---|
| setup_api.go、setup_settings.go、provision.go、recovery.go、card_audit.go | 备份设置、首次制卡、原厂文件库、恢复卡准备及独立复核 |
| app_watch.go、app_repair.go、web/apps.js、web/apps.css | 自动探测、卡片身份、P2.6 文件核对、仅新增和补件记录 |
| main.go、server.go、web/ | 一次性本地会话、操作串行化、窗口和交互 |
| platform_windows.go、civ.go、radio.go、meters.go、settings.go | SetupAPI、Win32 COM、CI-V 帧和设置白名单、模拟设备 |
| bench*.go、validation.go、panel.go、timeline.go、report.go | 轮次、触发证据、回读、分钟统计和离线报告 |
| diagnostics.go、live.go、transfer.go、logs.go、visual.go、versions.go | 独立 P2.6 诊断、固定只读数据传输、日志和画面、原厂版本表 |
| package.go、reference/ | 识别原始数据、包内元数据编辑、基线指纹和再校验 |
| storage.go、plans.go、apply.go | 限定卡路径、检查卷身份、写前备份、复读和恢复 |
| tests/、*_test.go | 浏览器、虚拟双串口、模拟故障、包/卡和接口回归 |

后续迭代需要保留版本信息来源的区分。测试新的运行固件时可直接使用 CI-V 和人工版本标签。当前编辑、写卡验收只覆盖本次列出的原厂文件以及已核对的 Fusion P2.6 发布基线。新固件含有程序代码或文件布局变化时，应针对新版本单独核对清单、应用格式、兼容性及恢复测试，不能把更改版本字段当作固件移植。

## 演练流程和指南

`tests/timed_session.py` 先确认普通启动时未连接串口，随后切换至演练，计时 30 秒并模拟掉线和窗口关闭。`tests/ui_flow.py` 从演练模式启动，覆盖两轮对比、版本表、控制、故障注入、屏幕比对、文件编辑、写卡及恢复。`tests/setup_flow.py` 验证首次检查、随包 P2.6、地区选择、备份、准备恢复卡、独立撤销和界面布局。`tests/app_flow.py` 验证自动提示、缺 2 个和缺 42 个应用、一键补齐、记录导出及不匹配拦截。`tests/app_hotplug.py` 在 Linux 演练进程之外更换其临时卡目录，验证无需手动扫描即可识别和移除两张卡，补件只写目标卡。测试只在演练模式写入临时目录。建议使用临时测试环境。

在 Linux 开发机上将浏览器测试脚本的 UI_ARTIFACTS 指向同一目录。浏览器测试脚本使用 -no-open 读取随机本机入口，请勿对外记录令牌。输出目录中的 test-fusion.zip 是专门用于回归测试的编辑结果，请勿部署。用 Pandoc 和 Python 打包离线图文指南。

```bash
export UI_ARTIFACTS=/tmp/desk-ui
export DESK_EXE=/tmp/stationdesk
mkdir -p /tmp/Fusion
cp "$SDZIP" /tmp/Fusion/IC705-Fusion-P2.6-SD.zip
python3 tests/setup_flow.py
python3 tests/timed_session.py
python3 tests/ui_flow.py
python3 tests/app_flow.py
python3 tests/aprs_flow.py
# 仅限 Linux 模拟二进制，切勿在下面一项使用 Windows EXE。
python3 tests/app_hotplug.py
python3 scripts/app_preview.py IC705-Station-Desk-v1.2.7-Preview.html
python3 tests/app_preview.py IC705-Station-Desk-v1.2.7-Preview.html
python3 scripts/guide.py "$UI_ARTIFACTS" Guide.zh-CN.html
```

### 生成发布包

`scripts/release_apps.py` 直接读取 P2.6 SD ZIP 并检查 48 项及 42 个应用的摘要和大小。`web/aprs26.html` 与 `web/map26.html` 是固件源码仓库下 `firmware/tools/p26_preview` 和 `firmware/tools/p26_map` 生成的离线网页。它们由 Go 内嵌。更新时同步替换并重建 EXE。运行 `python3 tests/aprs_flow.py` 核对使用指南的两个独立入口。使用发行文档、预览与验收清单所在目录作为下方第三个参数。

```bash
python3 scripts/release_apps.py /tmp/IC705-Station-Desk.exe "$SDZIP" . IC705-Station-Desk-Win64-v1.2.7.zip
python3 scripts/release_source.py IC705-Station-Desk-Source-v1.2.7.zip
```

### 从 P2、P2.1、P2.2、P2.3、P2.4 和 P2.5 回归

可设置 `OLD_SDZIP` 指向原始 P2 SD ZIP，设置 `P21_SDZIP` 指向原始 P2.1 SD ZIP，设置 `P22_SDZIP` 指向原始 P2.2 SD ZIP，设置 `P23_SDZIP` 指向原始 P2.3 SD ZIP，设置 `P24_SDZIP` 指向原始 P2.4 SD ZIP，设置 `P25_SDZIP` 指向原始 P2.5 SD ZIP。额外运行 `go test -run TestP2ToP26AndBack -count=1 -v`。测试仅使用临时目录，核对升级、暂停、恢复和回退后的程序与个人文件。`TestP26Sample` 验证诊断记录、读数丢失和关机项目必须人工确认。
