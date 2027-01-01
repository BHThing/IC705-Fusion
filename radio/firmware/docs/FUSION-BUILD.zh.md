# Fusion P2.6 构建和验收

目的为生成一份供**已有相应 ShackBox SD 启动环境**更新的文件夹及 ZIP。全部自动测试使用本机文件、模拟卡、回环接口或模拟器，不连接电台。更新与回退操作见 [使用指南](FUSION-P2.zh.md)。

<a id="ui-preview"></a>
## 后续版本的可交互 UI 预览

每次添加功能时，同步更新可操作的预览。优先交付独立、可离线打开的 HTML，用版本号标明对应固件或桌面软件。预览随本次成果一起提供，保存在设备写卡目录之外。

- **从实际入口操作。** 按本版菜单和实体键的逻辑进入新功能，能操作、观察结果、取消或返回，再次体验。涉及后台功能时，用模拟输入演示用户能看到的状态变化。
- **模拟相关控件。** 涉及点按、长按、滑动或列表选择时，支持对应动作。涉及主旋钮、MULTI 或 TWIN PBT 时，支持相应的旋转、短按和长按，桌面端可用鼠标滚轮，触屏端提供可点按或拖动的等效操作。数值、指示和图形随操作更新。
- **呈现真实反馈。** 有时序或进度的功能应能演示动态变化。按功能覆盖正常结果及有意义的异常或恢复路径。电台界面沿用 480 × 272 布局，按本版语言选项核对中英文显示。
- **隔离真实操作。** 标明模拟数据和预览范围。发射、写卡、删除、调谐等操作只作用于预览中的临时状态，不连接电台或修改用户文件。
- **交付前走通。** 在桌面和触屏布局分别从入口操作到结果，再返回或复位。核对关键状态与本版逻辑一致，检查离线资源、控件遮挡和脚本错误。在交付说明中列出每项新功能的入口、试用动作、预期反馈和预览链接。预览结果与实机验证分开记录。

## 1　获取对应版本的源文件

在 [IC705-Fusion](https://github.com/BHThing/IC705-Fusion) 选择 `p2.6` 标签，下载源码后进入 `radio/`。如已解压独立固件源码包，直接进入含 `Cargo.toml` 和 `firmware/` 的目录。本文的命令均从这里执行，构建应使用全新的目录。请保留语言表行尾的空格。

源码包含 [codec2 1.3.0](https://github.com/drowe67/codec2/tree/78bad410515690eac071865dd564f1cf1c44f8db) 的未修改源码及 LGPL 许可。其他依赖在首次编译时取得。仅面向现有 SD 启动环境，不需要原厂固件或引导安装工具。上游独立工具用到的合成证书测试文件不随包提供，测试脚本保留在 `tools/shackbox-tq8/testdata/`，不影响本固件构建。

发行包 `IC705-Fusion-P2.6-SD.zip` 的 SHA-256 为 `cbf66f3525e7b6cd4cadf09aca3ebf60bb9297f6a26b0f2fe0b9dbadd890a05a`。压缩包名称和目录名均需与原版一致，文件时间和链接顺序也可能影响比对结果。

## 2　工具和版本

开发环境为 Linux x86-64。Windows 可用 WSL2。首次构建需要 Git、网络和可执行 32 位程序的环境。准备 GNU Make、gcc/g++、gcc-multilib、libc6-dev-i386、bison、flex、m4、gperf、Python 3.10+ 和 Rust。验证用到了 dosfstools、mtools、pkg-config、Pillow 和 NumPy。SDL2 仅在需要窗口时使用。Linux 内核禁用 IA32 兼容时，SHARC 编译器无法直接运行，需改用能运行 i386 的 Linux 环境或使用已构建的兼容工具链。

| 依赖 | 本次使用的版本或来源 |
|---|---|
| Rust | 1.97.0，`armv7a-none-eabihf`，随附 Cargo.lock |
| ARM | xPack GNU Arm Embedded GCC 9.3.1 20200408，PlatformIO `platformio/toolchain-gccarmnoneeabi@1.90301.200702`。`arm-none-eabi-gcc`、`objdump`、`objcopy`、`nm` 须在 PATH |
| SHARC | [va3bpf/sharc-toolchain](https://github.com/va3bpf/sharc-toolchain/tree/0e55aca69568d8dfb5d52cb4c954e60b5a975e47)，由 `firmware/tools/sharc/build_dsp.py` 自动构建或用 `SHARC_TOOLCHAIN` 指定 |
| RTOS / UI | FreeRTOS-Kernel V11.1.0，LVGL v9.2.2，含其 TJpgDec。版本在 `firmware/src/Makefile` 开头 |
| 网络 | Zephyr hal_ti `ea2fbe6f88d702191df43b2f42f3a6b674bdcb17` 的 SimpleLink 网络驱动 |
| 字体 | Debian `fonts-noto-cjk` 的 NotoSansCJK-Regular.ttc，按 PostScript 名选 SC。也可直接给 NotoSansCJKsc-Regular.otf。保留 SIL OFL |
| 主机 | Python 3.12.14，Pillow 13.0.0，fontTools 4.61.1，NumPy 2.3.5。独立解码对照使用 sstv 0.2.0 和 PySSTV 0.5.10 |

使用可执行上述编译工具的环境，固定 Rust 和 Python 依赖后构建。`--out` 指向尚不存在的本地目录，切勿指向正在使用的 SD 卡。

```sh
rustup toolchain install 1.97.0 --profile minimal
export RUSTUP_TOOLCHAIN=1.97.0
# 重现 P2.6 发行包时，在首次编译之前固定到 2026-12-31 UTC
export SOURCE_DATE_EPOCH=1798675200 TZ=UTC
rustup target add armv7a-none-eabihf
python3 -m venv ../p2-env
. ../p2-env/bin/activate
python3 -m pip install Pillow==13.0.0 fonttools==4.61.1 numpy==2.3.5
arm-none-eabi-gcc --version
export FONT=/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc
export DIST="$PWD/../IC705-Fusion-P2.6-SD"
python3 firmware/tools/build_fusion.py --font "$FONT" -j3 --out "$DIST" --zip
python3 "$DIST/fusion_sd.py" verify
```

脚本依次编译 Rust 静态库、ARM 主程序和 42 个卡上应用、SHARC 程序，再验证语言表、字形和文件头，写入 SHA-256 清单并校验 ZIP。`--stage-only` 仅适于已确认所有目标都是当前版本时重新打包。`BOOT.BIN` 是 SD 卡程序。构建脚本不读取任何 Icom 包，不生成设备更新文件。

### 固定版本与重建对比

**跨日重建。** `app/utc_clock.c` 和 `app/bug_card.c` 使用编译器的 `__DATE__`。构建 P2.6 归档版时请在首次编译前设置 `SOURCE_DATE_EPOCH=1798675200`，并使用空的构建目录。不同日期会改变主程序、清单和校验页。`--stage-only` 不会重编已存在的目标文件。开发后续版本时请改用新版本的真实构建日期，避免沿用旧日期作为时钟下限。



本次发布的 `IC705-Fusion-P2.6-SD.zip` 文件 SHA-256 为 `cbf66f3525e7b6cd4cadf09aca3ebf60bb9297f6a26b0f2fe0b9dbadd890a05a`。请保持输出目录名为 `IC705-Fusion-P2.6-SD`，因为目录名也会写入 ZIP。运行 `sha256sum "$DIST.zip"` 可比对压缩包。解压后执行 `python3 "$DIST/fusion_sd.py" verify` 可核验其中的 48 个卡文件。

`firmware/src/gui/p2_lvgl.order` 固定 LVGL v9.2.2 的 311 个 C 源文件的链接顺序。不同文件系统返回的目录顺序可能相反，导致主程序及 ALE、MAP、NWRSAME、WEFAX、XARA 的地址和校验值不同。构建时检查目录中的源码集合。更新 LVGL 后请重新评估清单、内存和界面测试。不同版本的编译器和压缩库也可能影响产物。保留以上版本后，单独清空并重建所有编译产物，在两处独立目录得到的 ZIP 字节相同。

完整构建还会调用 `firmware/tools/test_fusion_arm.py`。它核验 44 个 ARM 文件、实际链接符号、打包前后的载荷与发射标志，确保手机接收服务和单图发射扩展仅在 SSTV 内，并确认 WEATHER 与 PROP 没有发射标志。

原有启动段、主程序和应用有各自的内存限制。更换工具链后请重新核对链接与栈检查，尤其是启动段余量很小。`Makefile` 将主程序链接选项限定在该目标。`stack_calls.txt` 标识了内嵌布局 JSON 和一处只读常量碰巧与代码地址同值的情形。更新常量或 LVGL 后需复核，不能把栈静态检查当成硬件压力测试。


### P2.6 的 APRS、iGate 和地图回归

在仓库根目录执行。`DIST` 指向已通过校验的 SD 发布目录，`CJK` 指向 NotoSansCJKsc-Regular.otf。预先安装 Rust 1.97.0、WebAssembly 标准库、Python 3.12、Pillow、Unicorn、fonttools、Brotli、Playwright 与 Chromium，设置 `CHROMIUM` 为浏览器可执行文件路径。执行前需按下文编译主机和 ARM 所用的 Rust 库，按上文构建目标镜像。mapbake 的主机版和网页工具使用同一份锁定的源码。

```sh
rustup target add wasm32-unknown-unknown
cargo build --release --locked -p mapbake
make -C firmware/src -f sim/sim.mk SDL=0 -j3 build/sim/shackbox-card build/sim/shackbox-sim
make -C firmware/src fusion-core FUSION_CORE='p2_gate p2_mail p2_lane p25_rf settings fpga_choice'
python3 firmware/tools/test_fusion_arm.py
python3 firmware/tools/test_tx_paths.py
python3 firmware/tools/p25_fixture.py ../p25-streets
python3 firmware/tools/test_fusion_p25.py "$DIST" ../p25-panel
python3 firmware/tools/test_fusion_p26_cycles.py "$DIST" ../p25-panel ../p26-cycles
python3 firmware/tools/test_settings_bytes.py
python3 firmware/tools/test_utc_users.py
python3 firmware/tools/test_fusion_p25_arm.py --sd "$DIST" --out ../p25-arm
python3 firmware/tools/p25_preview/bundle.py ../p25-panel ../p25-streets/roads.json "$CJK" ../IC705-Fusion-P2.6-APRS.html
python3 firmware/tools/test_fusion_p25_preview.py ../IC705-Fusion-P2.6-APRS.html ../p25-preview
python3 firmware/tools/p25_map/bundle.py ../p25-streets/mock.osm ../IC705-Fusion-P2.6-Map.html
python3 firmware/tools/test_fusion_p25_map.py ../IC705-Fusion-P2.6-Map.html ../p25-maps
```

`test_fusion_p25_arm.py` 取 SD 包中的 APP.BIN，先与 ELF 对应的实际载荷逐字节比对，再用 Cortex-A9 仿真器运行主界面。注入模拟按键、旋钮、合法收包和分段网络应答。射频收包入口、SD 外设、网络套接字以受控输入代替。射频发射保持关闭。主机 `test_p25_rf.c` 使用真实调制解调库做音频回环。`test_p2_gate.c` 覆盖短写入、撤销订阅、重连、只读登录、拒绝登录、定时发布和去重。`test_p2_mail.c` 检查消息编号、回执、重发、去重和双向转发限制。`test_p2_lane.c` 在主机上将真实的 AFSK 音频回送解调器，检查发信、自动 ACK 和第三方帧。ARM 另检查总发射关闭、弹窗超时、重复报文、EXIT、小箭头和回复。`p26bench` 仅存在于离线模拟器。不要把测试数据、示例道路、模拟账号或网页放进 SD 程序目录。

P2.6 固定的地图与网页发布材料只使用生成的演示路网。制图页会对生成的 V1、V2 逐项读回并用同一地图解析库校验。独立网页通过内容安全策略关闭网络，相关检查使用离线浏览器上下文。APRS-IS 的服务状态、调制电平与日本版电台实机行为须由机主另验。

### 兼容功能的回归检查

仅面向已能从 SD 启动的机器。本版保留 P2 至 P2.5 的 `BOOT.BIN`，SHA-256 为 `1b66a85d73269e582a51341d4ec76101528ba6ec9f889207b2e9d1280627dcac`。主程序的内存检查余量为 118,092 字节，计入 USB 预留后为 52,556 字节。GUI 任务的静态栈估计为 25,504 / 32,768 字节。请保留 `app/main.c` 的延迟刷新，避免在触摸回调期间嵌套重绘。

在仓库根目录运行以下命令。`DIST` 为前面已编译的发布目录。先安装下文列出的 Python 依赖、主机编译器，编译 Rust 主机版静态库并设置 `SBX_MODES_LIB` 和 `SBX_MODES_HOST_LIB`。输出目录应不存在。

```sh
make -C firmware/src -f sim/sim.mk SDL=0 -j3 build/sim/shackbox-card build/sim/shackbox-sim
python3 firmware/tools/test_fusion_p21.py --package "$DIST" --out ../p21-live --loops 40
python3 firmware/tools/test_fusion_p22.py --package "$DIST" --out ../p22-panel --loops 40
python3 firmware/tools/test_fusion_p22_arm.py --sd "$DIST"
python3 firmware/tools/test_fusion_p22_bus_arm.py --sd "$DIST"
python3 firmware/tools/test_fusion_p22_panel_arm.py --sd "$DIST" --ui ../p21-live --out ../p22-target
python3 firmware/tools/test_fusion_p22_dials_arm.py --sd "$DIST" --out ../p22-dials
python3 firmware/tools/test_fusion_p23.py --package "$DIST" --out ../p23-main --loops 40
for suite in clock home controls receive scope
do
  python3 "firmware/tools/test_fusion_p23_${suite}_arm.py" --sd "$DIST" --out ../p23-arm
done
python3 firmware/tools/test_utc_users.py
python3 firmware/tools/test_settings_bytes.py
python3 firmware/tools/test_tx_paths.py
python3 firmware/tools/test_tone_wiring.py
make -C firmware/src fusion-if-response
```

`test_fusion_p23.py` 使用 Linux、`mkfs.fat` 和 `mcopy`。它为每组测试创建已解除目录链接的临时 FAT 镜像，使用同一份镜像跨进程冷启动，检查自动校时、服务器、时区、主屏、滤波参数和 FIX EDGE。损坏最近的一份副本后验证旧记录能否恢复。无需真实 SD 卡。模拟器的 `FUSION_SIM_DISK_FD` 只接受测试进程的临时普通文件描述符。新旧 ARM 套件共用匹配的 ARM 符号和本机模拟器。五个 P2.6 脚本的 `--out` 指向同一目录，不要在不同版本间混用输出。

`test_fusion_p23_clock_arm.py` 在主程序的 ARM 代码上以回环数据报代替 Wi-Fi 芯片，模拟 DNS、对端、网络异常与限速，实测本机数据报往返。它不访问外部 NTP 服务。`home` 验证 VFO、CALL、存储、仪表及语音。`controls` 检查物理按键、旋钮、频谱、接收设置和功率键。`receive` 注入 CW 音频、D-STAR 头和 DATA 状态。`scope` 检查中心、固定、两种滚动、边界编辑及超出硬件范围的处理。具体菜单路径与差异见[原厂操作对照](FUSION-P23-CONTROLS.zh.md)。

测试目录中的 `test_p2_clock.c`、`test_p2_notch.c`、`test_p2_cw_align.c`、`test_p2_edges.c` 已包含在 `fusion-core`。可另用 Sanitizer 做主机边界检查，在源码根目录执行以下命令。

```sh
make -C firmware/src fusion-core FUSION_CORE="p2_clock p2_notch p2_cw_align p2_edges" \
  HOSTCC="gcc -fsanitize=address,undefined -fno-sanitize-recover=all -no-pie"
```

`test_fusion_p21.py` 继续回放天气、地图、卫星、固定坐标、语言恢复、慢卡、写入失败等流程，并改用只读 DC 状态页。`test_fusion_p22.py` 覆盖滚轮步长、频差方向和草稿、外部换频作废、存储信道保护、RIT、ΔTX、滤波器和 PBT。`test_fusion_p22_dials_arm.py` 用 SD 包中的 ARM 指令，模拟 MTU2、引脚格雷码、按键与触摸，经过真实输入队列进入 LVGL，检查调谐值和寄存设置，不向电台发命令。

`test_fusion_p22_arm.py` 核对主程序和 42 个应用的 DC、POWER 下降沿、待机、持续接入 DC 时的复位请求与失败回退。`test_fusion_p22_panel_arm.py` 从主程序模拟按电源键直至待机，覆盖 I²C 正常及失败、已接和未接 DC，复核位置和电源页像素。`test_fusion_p22_bus_arm.py` 解码 ARM 代码驱动的 I²C 引脚，注入 NACK 和总线故障。主机 `test_charger.c` 另测关机清理和在机充电。详见[关机唤醒与实机验证范围](FUSION-P23-POWER.md)。

`info` 在开机接收状态下输出 `Fusion live`、`Fusion time`、`Fusion panel`、`Fusion IF`、`Fusion home` 和 `Fusion RX`。它们由主界面定期快照生成，不接管旋钮、不写充电寄存器，也无法表示关机后的读数。`SETTINGS.BIN` v3 的最大已知正文为 1,116 字节。频差低位和新滤波项目见 [settings 布局](SETTINGS_MAP.md)。回退时使用原卡或同版本的整卡备份。

`fusion-if-response` 在生产 DSP 的 C 实现上注入合成信号。可另装 NumPy、SciPy，执行下列可选的 SHARC 指令仿真。首次使用需取得 `upstream_sim.py` 指明的公开仿真器。它验证 SD 中自编译的 DSP 程序，在虚拟外设上运行，无法证明模拟前端、天线或实机电源性能。

```sh
python3 firmware/tools/sharc/test_dsp_boot.py firmware/src/build/dsp/DSPPROG.BIN firmware/src/build/dsp/dsp.dump
```

### 双语资源和内存

共用界面只保留 `ui/lang/en.txt` 和 `ui/lang/zh.txt`。独立应用把自己的中英文提示直接编入程序。`apps.txt` 决定主程序和应用的词条范围。上游历史记录中的其他语言和测试选项不适用于这个版本。内置 English，SD 加载简体中文，保留所有机型地区限制。启动时两遍解析都核验语言名和假名，拒绝旧版其他语言文件。这个检查仅针对界面语言表，用户收到的文字和图片保持原样。

在 `firmware/src` 运行 `make fusion-language` 可复核。P2.6 完整中文表 144,890 字节，3,981 个键。去除与英文相同的词条后保留 3,681 项，`LANG.TXT` 为 139,616 字节。卡上 `LANG.FNT` 含 856 个补充字符，12、14、16、18 像素，2 位灰度，222,544 字节。主程序的 2,747 个键需要 59,375 字节正文与索引。

Fusion 新控件使用思源黑体 CN，14、16、18、22 像素为界面文字，36 和 54 像素为数字。字形和图标直接编译进程序，开机页不依赖外部图片或网络。生成的 `app/p2_fonts.inc`、`app/p2_icons.inc` 和 `app/p2_icons.h` 随源码提供。修改中文或图标后重新生成需安装 Pillow 和 Python Playwright，并提供 Source Han Sans CN 2.005 的 Medium.otf、Bold.otf。用 `CHROMIUM` 指定可执行文件路径，执行 `python3 firmware/tools/fusion_ui_assets.py --icons --fonts 字体目录`。少数字形回退到原有字库。字体许可见 `firmware/tools/fonts`。

普通构建直接包含 `firmware/src/app/p2_voice.inc`。如需更改语音，安装 `espeakng-loader==0.2.4`、SciPy 和 NumPy 后执行 `python3 firmware/tools/build_fusion_voice.py`，检查差异并重跑语音 ARM 回放。电台只带预生成的中英文语音数据和本地播放器。更改 `app/p2_adjust.inc`、`app/p2_scope.inc` 中的中文后也应检查字库。22 px 字库只保留实际使用的较大标签，避免占用额外常驻内存。

### 上卡应用如何节省空间

共用页面的 32 个应用按实际使用的词组分别生成英文表。`page_language.py` 读取 ARM 编译器生成的依赖文件，保留每个引用前缀下的全部条目，包括宏拼接、错误提示和索引选项。全部 ID、英文回退和键哈希保持原编号。未使用的文本在该程序中为空，语言读取器自动跳过这些行。每个链接结果的英文池低于 64 KiB，英文偏移量可用 16 位。主程序的表和应用模板不受影响。

`test_page_language.py --compiler` 除了逐 ID 核对上卡文件，还用目标编译器和原编译参数独立展开宏，检查实际使用的 ID 是否全部保留。`build_fusion.py` 完整编译时自动运行。`--stage-only` 使用已有二进制，不能替代重新编译和核验。要求 GCC 生成的 `.d`、`build/words/*.json` 和 `.elf` 与当前源文件一致。

ARM 测试会对 32 个页面程序逐项比较词条文本和索引。以本次生成结果为例，SSTV 保留 541 个键、正文和索引占 16,692 字节，天气保留 520 个键、占 16,505 字节。字库、图像缓存和任务栈另外计算。

ALE、CWSKIM、FREEDV、HAMCLOCK、JS8、JT9、MAP、NWRSAME、WEFAX、XARA 共 10 个独立应用由 `apps/kit/kit_legacy.c` 加载小字库。每个程序从 `LANG.FNT` 选择需要的 14 像素字形，固定缓冲区，不占解码器的动态堆。读卡、核对中英文包版本和字形顺序均在读卡任务进行。界面等待约 2.5 秒，超时、文件不全、旧包或载入失败时保留内置英文，当前会话不再切换字体。校验码只识别配套资源，不能验证来源。只使用自己信任、已核验的 SD 更新包。

共用表修改后，在 `firmware/src` 依次运行 `python3 ../tools/lang.py gen` 和 `python3 ../tools/kit_language.py` 并重新构建。独立应用新增提示用 `KT` 或 `KT_WHEN` 声明。若引入字库里没有的字符，生成器会报错。扩展字符集时须同时更新字体、测试向量和小字库存储上限。不要直接手改 `kit_legacy_text.inc`。

## 3　离线回归

P2.6 选择页、屏幕切换、实际传递给卡上应用的参数和数字照片的测试见下列命令。先编译下文的界面模拟器。ARM 测试需要 `unicorn==2.1.4`、`pyelftools==0.32` 和与编译输出完全匹配的 `$DIST`。离线校验页测试需要本地 Chromium 和 Python Playwright。离线输入均为合成数据或历史样本。

```sh
python3 firmware/tools/test_fusion_p2.py --package "$DIST" --out ../p2-ui
python3 firmware/tools/fusion_p22_gallery.py --tools ../p21-live --main ../p2-ui --panel ../p22-panel --arm ../p22-dials --newarm ../p23-arm --newpanel ../p23-main --out ../IC705-Fusion-P2.6-Screens.html
python3 firmware/tools/test_fusion_start_arm.py --sd "$DIST" --ui ../p2-ui --out ../p2-start
python3 firmware/tools/test_fusion_picker_arm.py --sd "$DIST" --out ../p22-picker
python3 firmware/tools/test_fusion_air_loop.py
python3 firmware/tools/test_fusion_air.py --shots ../p2-air
python3 firmware/tools/test_fusion_sd_check.py "$DIST"
python3 firmware/tools/test_menu_tiles.py
python3 firmware/tools/test_sd_paths.py
```

模拟器只用于功能回放。ARM 测试以 ELF 为符号表、以实际 SD 包程序体为执行内容，替代 LCD 输出并注入触摸事件。`test_fusion_start_arm.py` 核对选择页、触摸响应和关机请求。上方 P2.6 测试还覆盖关机控制流。它们都不能验证启动引导、真实硬件关机或原厂二次开机。


先准备主机版静态库。`fusion-check` 包含主机单元测试、协议传输、真实 FAT 镜像、完整音频回环、CSV 报告生成、缓存和 SD 工具测试。它还从 Rust 的模式表重新生成 C 数据并与仓库版本比较，同时核对两套 FFI 头文件。只使用 CPU，运行可能较久。

```sh
export SBX_MODES_LIB="$PWD/target/armv7a-none-eabihf/release/libshackbox_modes.a"
export SBX_MODES_HOST_LIB="$PWD/target/release/libshackbox_modes.a"
cargo build --locked --release -p shackbox-ffi
cargo test --locked --release -p weather -p sstv --no-fail-fast
cargo test --locked --release -p shackbox-ffi --lib -- sstv_if weather_if --test-threads=1
( cd crates/shackbox-ffi/c && make test_sstv test_weather && ./test_weather && ./test_sstv )
python3 tools/test_ca_bundle.py
make -C firmware/src -j3 fusion-check
```

要复现第一组外部对照，用下面两行替换上面的最后一行。外部程序只在主机上作为对测工具运行，不进入电台程序。数据在 `firmware/src/build/fusion/interop.csv` 和 `samples/`，生成 Robot BW 8、Robot 12 彩色、Robot 36、Martin M1、PD50 和 AVT 90 的 PNG 与 WAV。它们仅为离线测试样本，测试图中无呼号。

```sh
python3 -m pip install sstv==0.2.0 PySSTV==0.5.10
make -C firmware/src -j3 fusion-check FUSION_REFERENCE=1
```

SSTV 的三个检验层次如下。

1. 以真实相位增量输出恢复音频，用独立的音调与奇偶校验读取 VIS，再用分配完整工作区的解码器检查尺寸、行数和峰值信噪比。PSNR 只反映指定合成图的重建质量。另测噪声、失谐、时钟误差和中断。
2. 18 种制式与 `sstv` 做双向互通。继续按 [独立软件桌面对测](../../tools/fusion-interop/README.md) 运行，OnAir 增加 6 种，mmsstv-portable 的 AVT 90（VIS x3）和 nSSTV 的彩色 Robot 12（3 ms 前置）各增加 1 种，共 26 种在同一软件上双向达标。另两种 Robot 黑白制式由 PySSTV 发出再由本机接收，反向由 slowrx 解码。对照 [逐项表格](FUSION-SSTV-28.csv)。另用 `test_fusion_timing.py` 测 Robot 12 彩色两种时序、BW 8、BW 24 和 AVT 90 两种前导的 4,312 个音调区间，并独立生成测试波形。
3. `test_fusion_flow.py` 建立两张空白 FAT 镜像。由模拟上传接收器保存两张不同 JPEG，选图进入真实发送路径，经音频采样传给接收任务，再在卡内写 BMP、重开、检查颜色与灰阶。FAT16 快测三种，FAT32 逐种覆盖，包括两种 Robot 12 时序和两种 AVT 90 前导。共保存 2 张 JPEG 和 30 张 BMP，检查 240 个色块。`mcopy` + Pillow 在固件文件系统之外再次读取核对。

`fusion-check` 同时写出 8 组 WAV 与 PNG，其中 `vis-000-porch.wav` 为 nSSTV 时序、`vis-068-x3.wav` 为三次 VIS。使用 SciPy 1.17.0 可另做离线信道复测。28 个默认制式加两种可选格式，每项模拟 15 种条件（包括音频信噪比 30、20、15、12 dB 的带限噪声），原始数据表保留未收齐的帧。这里的 25 dB 为图像 PSNR 判据，与注入噪声的音频信噪比是两个量。

```sh
python3 firmware/tools/test_fusion_channel.py --root . --variants --out ../SSTV-CHANNEL.csv
```

UI 仿真只在电脑上运行。它用自身的测试卡副本，使用卡上中文和字体文件。`SSTV-sim` 使用模拟设备和状态机，`WEATHER-card` 连接主机版 Rust 数据读取器。截图保留 480×272 原始分辨率。

```sh
make -C firmware/src -f sim/sim.mk -j3 SDL=0 build/sim/shackbox-sim \
  build/sim/WEATHER-card build/sim/WEATHER-sim build/sim/SSTV-sim \
  build/sim/SAT-sim build/sim/PROP-sim
python3 firmware/tools/test_fusion_ui.py --package "$DIST" --out ../p2-shots
python3 firmware/tools/fusion_gallery.py --ui ../p2-shots --out ../p2-preview.html
make -C firmware/src test
```

> 另可对主程序和独立应用执行双语检查。以下路径从项目根目录开始。`--out` 须指向新目录。
>
> ```sh
> make -C firmware/src -f sim/sim.mk -j3 SDL=0 sim
> python3 firmware/tools/test_fusion_bilingual.py --package "$DIST" --out ../p2-bilingual
> ```
>
> `--part menus` 仅需 `shackbox-sim`。从固件导航表顺序取入口，英文和中文分别启动，每页核对页面名、控件边界、文字及截图。这里使用仅有语言资源的临时卡，专门覆盖主程序的应用入口和卡上程序缺失时的提示。`--part apps` 独立验证具有标准页面模拟器的应用，检查打开、布局和 EXIT 交回主程序。这一项不包括没有独立页面模拟器的应用。可重复传入 `--only SSTV`、`--only "SD CARD"` 等精确名称。结果保存在 `results.json` 和对应的截图、脚本与日志里。即使中英画面有像素差，也不能据此推断每个动态状态都已经翻译。

模拟器同时覆盖手机、收图、8 张分页、多选、查看、选用和删除。用临时 FAT 卷验证 3 张手机图片的 7 种选择和 2 张接收图片的 3 种选择，逐张核对余图、制式预览、整页删除和空相册。`test_sstv_rx.c` 还模拟同名文件、内容变化和删除第二张时卡写入故障。锁定期间左侧确认无效，右侧原删除键和 EXIT 可取消。SD 操作由卡任务执行，单页 8 个 80×64 的 RGB565 缩略图占 81,920 字节，放大复用原有预览缓冲，不给每个文件常驻分配全图。

倒数第二行把测试画面打包成可离线打开的 HTML。可直接点选天气、HF 和 V/U 页、左下角说明，以及图片网格、放大、多选、模拟删除、SSTV 制式和两个兼容选项。在“传图和相册”中点手机传图，点示例电台 IP 模拟来图，核对地址并接收。可选三张手机图片及两张收图，点发送进入制式选择，换制式时保留同一幅图，点右下角回到原图。在“频段”中可逐一选择 12 个波段，点主屏频率重新打开选择器，再点右下角返回或切到另一波段。预览不启用网络、音频或射频。若另有实际响应的截图，可加 `--online 回放截图目录 --sample 采集目录/sample.txt`。继续添加 `--region om89 另一组截图目录 另一组采集目录/sample.txt` 可放入其他网格。每个附加网格使用不同的字母数字标识，包含 `wx.png`、`hf.png`、`vu.png`、`detail.png`，切换标签会保留网格。

制式选择页的入口为 `#pick`，直接看弹窗可用 `#mode-list`。在模拟器脚本中，连续的 `ui touch down X Y`、`ui touch move X Y`、`ui touch up X Y` 分别代表按下、移动和松手。动作之间插入 `wait`，让 LVGL 读取手势。回归覆盖首尾边界、横向滑动、停留、点选、取消、重开定位、发射键遮挡、空闲超时和长帧重新确认。

可选的浏览器回归需要 Python Playwright 与 Chromium，仅使用本地 HTML。ARM 回归使用下文的 Unicorn 和 pyelftools 依赖，须有配套的本机构建和 SD 目录。

```sh
python3 firmware/tools/test_fusion_picker.py ../p2-preview.html
python3 firmware/tools/test_fusion_picker_arm.py --sd "$DIST" --ui ../p2-shots --out ../p2-picker-arm
```

第二条命令执行 SD 包内的 `SSTV.BIN`。它通过程序中的 `lv_port_touch` 入口注入模拟触点，用记录函数接收选中序号或取消信号。中英文分别覆盖 28 个列表位置的 5 行，共 280 次点选。66 张画面的弹窗内部按 LCD 的 RGB565 颜色逐像素比较。底层测试画布和电台收发路径不在这个测试内。

上游整套主机回归 `make -C firmware/src test` 的部分测试使用真实时钟，可能超过一小时。个别上游测试依赖上游代码树或开发环境。在解压版缺少网站或首次安装目录的情况下，可在完整 Git 仓库上应用补丁再做上游回归。

还可以在完整上游仓库中，用上游 `site/card` 作旧版卡的样本，做安装、原厂临时启动文件切换、恢复、还原和照片保留演练。这里使用 ZIP 路径和**测试样本**路径，不要传入自己的卡。

```sh
python3 firmware/tools/test_fusion_package.py "$DIST.zip" site/card
```

只有源码 ZIP 和本版 SD 包时也可以单独检查语言资源。此命令解包到临时目录，核对清单、逐条译文和英文回退，直接解析 `LANG.FNT` 的四套字号。每个码点必须恰好是界面所需的补充字符，每个字形须有有效边界和非空笔画。它不运行安装和还原演练。

```sh
python3 firmware/tools/test_fusion_package.py "$DIST.zip" --language-only
```

`test_fusion_transfer.py --sanitize` 编译实际的 `wifi/photo_socket.c`，用本机回环套接字替代 SimpleLink 模块。链路测试覆盖地址和端口、确认、分包、短写、暂时无可用数据、大小上限、无效格式、解码颜色和关闭两端套接字。另由 `test_st4001.c` 模拟拒收、掉线、等待超时和末包时取消。若已另行取得并核验 [SQ5T WIT](https://github.com/sq5t/ic-705-tools/tree/4c3b6eb982afce2fa19257c317fb6e623d2d4643/wit) 的脚本，可用 `python3 firmware/tools/test_fusion_transfer.py --sanitize --wit /path/to/wit.py` 多做一次参考发送端互通。测试脚本会运行此程序，请只传入可信版本。此测试不能替代手机官方 App。


### 准备卫星接收资料

使用 [资料准备工具](FUSION-SAT.zh.md) 可以从 AMSAT 或 CelesTrak 获取星历，也可以用本地文本离线准备。以下第一条命令使用模拟卡里的历史数据和固定时钟，验证文件生成、字段检查、选择、过期处理和失败时不写卡，不会访问网络。第二条命令仅当需要实际新数据时运行，输出目录须为电脑上的新目录。

```sh
python3 firmware/tools/test_fusion_sat_card.py
python3 firmware/tools/fusion_sat.py --source amsat --out ../sat-ready
```

### 卫星下行的独立对照

`SAT-sim` 的扩展检查还需 `sgp4==2.25`，仅用于电脑参考计算，不进入电台。安装依赖后可断网运行以下命令。

```sh
python3 firmware/tools/test_fusion_sat.py --package "$DIST" --out ../p2-sat
```

回放上游 `firmware/sim/card/IC-705/SAT` 中的历史星历和 `app_sat.txt` 脚本。用独立 SGP4 计算 SO-50 位置，再用距离的中心差分估计频移。每种语言核对 15 个时刻的接收机最终频率与星图标记，包含西北方位样本。验收窗为 200 Hz 和 3.5 像素，含 FM 的 100 Hz 取整、模拟时钟和显示采样。额外检查自动、手选、切换、缺少下行配置等情况。只在主机回放，不能用于确认当天轨道或判断卫星是否在工作。

### ARM 语言测试及双语操作手册

完成主机模拟器和 ARM 构建后，在项目根目录运行以下命令。`DIST` 指向同一批已构建的 SD 更新目录。选择尚不存在的输出目录。请使用自己编译的程序文件。

```sh
python3 -m pip install unicorn==2.1.4 pyelftools==0.32 Pillow
python3 firmware/tools/test_target_language.py --sd "$DIST" --out ../p2-arm
python3 firmware/tools/fusion_reference.py --ui ../p2-shots \
  --pages ../p2-bilingual --sat ../p2-sat --arm ../p2-arm --p2 ../p2-ui --out ../p2-bilingual.html
python3 firmware/tools/fusion_screens.py --p2 ../p2-ui --boot ../p2-start \
  --picker ../p2-picker-arm --ui ../p2-shots --sat ../p2-sat --out ../p2-screens.html
```

`test_target_language.py` 在 Cortex-A9 指令模拟中运行 ARM 文件中的函数，校验文件头、载荷和链接产物的一致性。检查主程序及 32 个页面程序的中英文、空槽和内存边界。其余 10 个应用使用内存中的碎片化 FAT16/FAT32 扇区运行读卡、按需取字和 LVGL 绘图。对照原字体的码位、尺寸和每个选中字形的像素，逐页确认显示标签的字形与边界。故障用例包括短文件、错版、超时、坏偏移和读扇区失败。`--only SSTV` 可单独复查一个应用，`--skip-damage` 可跳过故障注入。

这个测试不启动整机、调度多任务、写实体卡或驱动射频。使用 ARM 应用的符号和当前数据结构布局；改变板卡、编译器或结构体后需复核测试内的地址和偏移量。出现故障时请保留输出和日志。

`p2-screens.html` 是面向日常操作的 50 组中英画面，开机页和制式列表使用目标程序的 ARM 测试截图。`p2-bilingual.html` 可在同一页同时对照中英文，便于查找入口。

完整手册按主题排列 82 组中英文运行画面，收录 3,981 条共用词条、198 条按应用去重的内置提示和 27 条 P2 快捷路径。带下划线的路径可以点击进入对应画面。可点「查相关词条」或按 `/` 搜索中文、英文及资源名。文件名后加 `#page1` 打开图库，`#mode-list` 打开制式弹窗对照，`#CWSKIM-key` 打开呼号键盘。`KIT_` 是手册检索编号，不能写进 `LANG.TXT`。词条中的 `%s`、`%d` 是运行时占位符。不提供 `--arm` 时只生成主机模拟器的 39 组画面。

## 4　在线源、真实响应回放

`fusion-feeds` 默认不联网。它把固件 C 与 Rust 产生的 5 个请求与独立的 Python 生成器对照，检查实际的 GET 路径和 HTTP 解析，再把 3 份卡上记录经不同实现读回。测试切分响应，覆盖分块传输和 Content-Length。`--capture` 仅在明确需要真实服务时用一次，发送公开示例网格 JO02AA 的位置，不发送设备或个人信息。获取后请反复用 `--replay`，不要轮询服务。N0NBH 至少间隔一小时。PSK Reporter 的开发文档建议至少间隔五分钟，电台及电脑缓存工具使用十五分钟。`--capture` 先替换 PSK Reporter 响应中的收发呼号，仍有公开网格、时间和频率，不要把该目录打入发布包。

```sh
# 以下第一行会访问外部服务。只想用内置样本，请运行 make -C firmware/src fusion-feeds。
python3 firmware/tools/test_fusion_feeds.py firmware/src/build/fusion/feeds --capture ../p2-response
python3 firmware/tools/test_fusion_feeds.py firmware/src/build/fusion/feeds --replay ../p2-response --save ../p2-records
```

`--save` 需要一个不存在的目录。请求位置为测试网格中心，Open-Meteo 返回的模式网格和小数位数可能不同。附带工具 `fusion_cache.py` 是另一条独立的电脑取数路径，适合电台模块不支持服务端证书链时更新卡内缓存。`HFPROP.BIN` 是全球参考，`VUPROP.BIN` 绑定取数地点，`SVU3` 格式分开记录 WSPR 和 PSK Reporter 时间戳、报告数、远距台对数与独立远距接收台数，`WEATHER.BIN` 的 SBWX v2 记录绑定预报位置。过期、异地、CRC 错误或字段非法时不显示有效评级。离线缓存不会免除数据服务商的频率与授权要求。具体来源、阈值、位置精度和鸣谢见使用指南。

WSPR 请求让服务器只返回汇总，不下发台站标识。PSK Reporter 的 `GET /query` 使用固定范围，全球名义上限 500 条，服务实测可返回 501 或 502 条。固件最多接受 512 条、224 KiB 响应正文、256 KiB 带 HTTP 头和分块的流。每个 XML 标签最多 1,023 字节。只保留当前标签、附近台对和每频段计数。断连或结束时清空去重表。超限、结构错误、TLS 失败、时钟或位置不符都不发布新样本。读取特定时间窗的报告不能证明连续覆盖。响应有效但没有附近报告时计为零，不能作为较差的证据。

## 5　代码入口与不变量

| 目录（相对仓库根目录） | 设计与检查重点 |
|---|---|
| `firmware/src/app/p2_clock.c`、`p2_clock_ui.c`、`wifi/fusion_ntp.c` | 校时状态机、自动与手动来源优先级、WLAN 任务上的单个 UDP 请求。时间修改不写共用 RTC，不增加定时发射许可 |
| `firmware/src/app/radio_ui.c`、`p2_filter.c`、`p2_adjust.inc`、`p2_scope.inc` | 主屏输入、主旋钮与 MULTI 角色、TWIN PBT、AGC、频谱窗口与接收参数 |
| `firmware/src/app/p2_bank.c`、`p2_edges.c` | 原有 512 字节双份波段记录的保留区承载校时和面板偏好，频谱边界另存双份。识别并放弃校验失败的副本 |
| `firmware/src/drivers/power.c`、`app/p2_charge.c` | POWER 与 DC 的待机唤醒源和保持接电时的一次复位请求。主屏只读诊断不控制关机后的橙灯或充电电流 |
| `firmware/src/dsp/notch.c`、`drivers/rx_dsp.c`、`app/p2_cw_align.c` | 接收音频陷波、接收选项及 CW 稳定音调识别，不主动键控 |
| `firmware/src/ui/lang`、`app/others_ui.c` | `zh.txt` 与英文键表一一对应。修改 `en.txt` 后在 `firmware/src` 运行 `python3 ../tools/lang.py gen`，同步中文词条，运行 `python3 ../tools/kit_language.py` 并重新制字。原厂切换界面只显示说明 |
| `firmware/tools/fusion_sd.py` | 校验卡上载荷并记录原文件、缺失文件和校验值。暂停启动后更新，最后启用新 BOOT。临时原厂切换只改文件名。工具不写设备闪存 |
| `firmware/src/app/st4001.c`、`apps/kit/kit_photo.c`、`wifi/photo_socket.c` | 帧解析、单连接生命周期、SimpleLink 轮询分离。SSTV 页手动开启，一次只收一张。用户同意后放行数据，不接受远端文件名，不自动发射。使用公开 WIT 的 1024 字节分包，兼容真实长度和参考发送器最后一个短包的特例 |
| `firmware/src/app/sstv_jpeg.c`、`sstv_rx.c`、`sstv_pic.c` | JPEG 限制和解码、SD 编号和读回、相册和原分辨率像素源。TJpgDec 的 BGR 顺序转换成 RGB565。解码、浏览和发射借用互斥。用户切换图片后使旧确认失效 |
| `firmware/src/app/sstv_ui.c`、`app/sstv_picker.h`、`apps/sstv/mode_ui.c` | 制式按钮与滚动列表。LVGL 负责垂直滚动、惯性和整行对齐。弹窗只返回行号或取消，发射确认留在操作页。弹窗打开时屏蔽底层按键，滚动不会选中或发射 |
| `crates/sstv`、`crates/shackbox-ffi` | 模式、收发和工作区。保留上游内部编号，增加 19～28。模式编号、VIS 和列表顺序不同。`cargo run --locked --release -q -p sstv --example radio_modes > firmware/src/app/sstv_profiles.inc` 可重建由短到长的界面表 |
| `firmware/src/app/sstv_tx.c`、`apps/sstv/sstv_guard.c`、`drivers/tx_guard.c` | 普通短帧与单张长帧分开处理。仅 SSTV 卡应用编入单张许可扩展。按帧时长预算并检查操作者 TOT，不调整用户设置，不撤销总发射、功率、过热、驻波、频率或冷却限制 |
| `crates/weather`、`crates/shackbox-ffi/src/weather_if.rs` | 世界预报、路径长度、位置绑定和 SBWX v1/v2。美国 NWS 路径保留。`sbx_wx_status` 的 C 结构必须与 Rust 定义同时修改 |
| `firmware/src/apps/weather` | `wx_panel.c` 布局和切页，`wx_scene.c` 整数绘制场景与图标，`wx_ui.c` 详细页。`hf_fetch.c` 调度单次联网，`hf_xml.c` 与 `vu_data.c` 解析有界响应，`vu_psk.c` 逐块筛选 PSK Reporter 的全球样本，`wx_fetch.c` 沿用原有天气路径 |
| `firmware/src/app/hf_ref.c`、`vu_ref.c`、`hf_card.c` | 时间、网格、太阳高度、分档和卡缓存。`app/radio_ui.c` 与 `ui/band_popup.c` 使用同一份有效数据，主界面不发起网络请求 |
| `firmware/src/apps/prop` | 新鲜且处于可用范围的 SFI 可作为链路预测输入。路径、时段和人工输入仍独立。全球评级不能替代链路预算 |

## 6　实机验收门槛

先完成[两种关机 DC 时序的实际验证](FUSION-P23-POWER.md)，用已确认正常的原厂模式作对照。保留备用卡。再完成原厂启动和只接收状态下的基本操作，再验证手机与无线芯片。分别记录 Android、iOS 版本、App 版本、照片尺寸、接收结果及文件名。在合法的测试条件下用匹配假负载、最低可用功率和独立接收机测试短帧，确认停止、超时、频率锁定和保护逻辑后再考虑长帧。没有射频、热测试或供电证据前，请保持开发版标识。操作表见 [实机记录](FUSION-P2.zh.md#6首次实机验收记录)。

## 室内时基回归

在主机 Rust 库和模拟器准备完成后，在 firmware/src 下执行 `make fusion-core FUSION_CORE=p2_sync`。该测试通过虚拟 16 kHz 音频回环驱动实际接收任务、调制解调器、自动通联与发射保护。执行 `python3 ../tools/test_fusion_p24.py --package /path/to/IC705-Fusion-P2.6-SD --out /tmp/indoor` 可检查中英文页面和接收调谐。测试不会连接电台。
