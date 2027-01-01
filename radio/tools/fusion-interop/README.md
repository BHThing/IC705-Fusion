# SSTV 桌面对测与结果说明

`onair_audio.cpp` 和 `avt_audio.cpp` 是独立编写的主机适配器，使用 GPL-3.0-or-later，许可全文见 [COPYING](COPYING)。其他脚本沿用仓库许可。目录内不含这两个外部项目的源文件或二进制文件。运行 `compare.py` 时才以指定的外部源码编译临时测试程序。它只通过 RGB 字节和浮点 PCM 标准输入输出与 Python 测试进程交换数据。该程序不会链接到 ShackBox、ARM 应用或 SD 包。

OnAir 临时测试程序的许可和鸣谢可用 `--credits` 查看。使用 [OnAir SDR](https://github.com/adswill/OnAir-SDR/tree/d411bcfdc2e2cef0ca376d21c677d8a267a1b671) 时请遵守该版本的 LICENSE、ADDITIONAL-TERMS.md 及各第三方许可。

> Based on OnAir by Kristijonas Adomaitis - https://on-air.dev
>
> OnAir contributors: https://github.com/adswill/OnAir-SDR/blob/main/CONTRIBUTORS.md

AVT 90 使用独立的 [mmsstv-portable](https://github.com/ssamjung2/mmsstv-portable/tree/bf37b7afb256361f2a0837992f80793ca1ec4c3e) 做对照。MMSSTV 由 JE3HHT Makoto Mori 和 Nobuyuki Oba 开发。该移植版的编解码库使用 LGPL-3.0-or-later，详见其 [授权说明](https://github.com/ssamjung2/mmsstv-portable/blob/bf37b7afb256361f2a0837992f80793ca1ec4c3e/LICENSING.md)。保留在桌面测试的临时目录中。未测试 Windows 原版 MMSSTV。

Robot 12 彩色的第二种时序使用 [Nana Agyare 的 nSSTV](https://github.com/wambo3/nSSTV/tree/098ce727595ce1bbadcff76ee65f0899fac19667) 测量。黑白 Robot 8 / 24 的发送方向由 [Jason Herald 的 slowrx.rs](https://github.com/jasonherald/slowrx.rs/tree/82bb1c2d5f141c802f51f27768d4825b1382eeb7) 接收。两个项目均采用 MIT 许可，slowrx.rs 衍生自 Oona Räisänen 的 slowrx。适配脚本 `robot.py` 在主机上读取这些项目的公开接口，源码和生成的可执行文件均不随固件分发。

## 复测

先按 [构建文档](../../firmware/docs/FUSION-BUILD.zh.md) 编译主机静态库并执行带 `FUSION_REFERENCE=1` 的 `fusion-check`，得到第一组对照结果。使用 g++ 14、Git、NumPy 和 SciPy。在 Linux 上，从仓库根目录运行以下命令。目录必须是可信且未经修改的外部源码。首次克隆可使用稀疏检出以减小磁盘占用。

```sh
python3 -m pip install scipy==1.17.0
git clone --filter=blob:none --no-checkout https://github.com/adswill/OnAir-SDR.git ../onair-reference
git -C ../onair-reference sparse-checkout set core/include core/src/hfdig core/src/dsp core/src/common
git -C ../onair-reference checkout --detach d411bcfdc2e2cef0ca376d21c677d8a267a1b671
git clone --filter=blob:none --no-checkout https://github.com/ssamjung2/mmsstv-portable.git ../mmsstv-reference
git -C ../mmsstv-reference checkout --detach bf37b7afb256361f2a0837992f80793ca1ec4c3e
git clone --filter=blob:none --no-checkout https://github.com/wambo3/nSSTV.git ../nsstv-reference
git -C ../nsstv-reference checkout --detach 098ce727595ce1bbadcff76ee65f0899fac19667
git clone --filter=blob:none --no-checkout https://github.com/jasonherald/slowrx.rs.git ../slowrx-reference
git -C ../slowrx-reference checkout --detach 82bb1c2d5f141c802f51f27768d4825b1382eeb7
RUSTUP_TOOLCHAIN=1.97.0 OPENBLAS_NUM_THREADS=1 python3 -B tools/fusion-interop/compare.py \
    --onair ../onair-reference --mmsstv ../mmsstv-reference \
    --slowrx ../slowrx-reference --nsstv ../nsstv-reference --out ../SSTV-28.csv
```

`--out` 是新的输出文件。结果合并 `sstv`、PySSTV、OnAir、mmsstv-portable、nSSTV 和 slowrx。后三项可分别省略，跳过对应测试。请使用可信的干净目录，主机将直接编译或运行所列代码。首次准备 slowrx 会下载 Cargo.lock 指定的依赖。不同浮点库或编译器可能让 PSNR 的小数位有变化。

## 测量约定

双方独立按各自的原生尺寸绘制同一归一化测试图。本机采样率为 12 kHz。OnAir 用 8 kHz，mmsstv-portable 分别用 12 kHz 和 48 kHz。跨采样率用 SciPy 多相滤波器转换。接收方需要自动识别 VIS、返回对应制式、尺寸和全部行。解码后没有对齐、裁边或调色。

PSNR 大于 25 dB 是本开发版在该合成图上的判据。双向达标要求同一个独立实现的两个方向都达到判据。PSNR 越高，逐像素误差越小。即使有完整的帧，边缘时序差异仍可能导致分数下降。测试不能证明空中互通或适用于所有同名制式的变体。

- 与 OnAir 有 24 种重合的制式，其中 20 种双向达标。
- Robot 12 彩色和 Robot BW 8/24 的起始和扫描时序有差别。保留 B-ICAT 的公开约定。Robot BW 8/24 由 PySSTV 发出、本机接收达到判据。反向交给 slowrx，核对 VIS、行数、尺寸和画质。按其 320×240 的输出分辨率另画同一张归一化参考图，没有修改其输出。
- Robot 36 的 OnAir 接收分数低于判据，使用 `sstv 0.2.0` 双向均达到判据。
- Robot 24 彩色及 Robot BW 12 采用不同水平像素数。对端 160、本机 320，均按接收方的原始尺寸评分。
- AVT 90 默认 VIS x1 发送给该移植版时只得到 236/240 行。改用 VIS x3 后，两端均完整收齐 240 行。本机为 256×240，对端为 320×240。表格的时长列为默认 VIS x1，外部互测使用 VIS x3，后者增加 1.82 秒。另有 `firmware/tools/test_fusion_timing.py` 直接检查 32 个数字字和 RGB 扫描，并用独立合成的波形验证接收。

| AVT 90 对端采样率 | 对端发、本机收 | 本机发、对端收 | 对端自测 |
|---|---:|---:|---:|
| 12 kHz | 39.93 dB | 31.23 dB | 37.22 dB |
| 48 kHz | 39.88 dB | 32.36 dB | 37.69 dB |

## Robot 两种时序与黑白对照

Robot 12 彩色在 `B-ICAT` 下使用 7/60/3/30 ms。在 `nSSTV` 下使用 7/3/60/30 ms，仍然每秒 10 行。前者的 3 毫秒为亮度后的奇偶行交替色同步，后者为亮度前的黑电平。接收时依据两个位置的音调偏差逐行累积判断。两种时序的 VIS 均为 0。下表均用接收器原始输出，未指定接收制式。

| Robot 12 使用 nSSTV 时序 | 对端发、本机收 | 本机发、对端收 | 对端自测 |
|---|---:|---:|---:|
| 12 kHz | 32.51 dB | 26.36 dB | 26.29 dB |
| 48 kHz | 32.42 dB | 25.45 dB | 25.17 dB |

| 本机发、slowrx 收 | 12 kHz | 44.1 kHz | 48 kHz |
|---|---:|---:|---:|
| Robot BW 8 | 27.22 dB | 27.59 dB | 26.84 dB |
| Robot BW 24 | 29.63 dB | 28.85 dB | 30.00 dB |

汇总表中有 26 种能与同一个独立软件双向达标，另两种黑白制式的两方向分别采用 PySSTV 和 slowrx。汇总只表示至少存在一种通过本次数字音频测试的组合，同名制式仍有不兼容变体。表内 OnAir 专列保留了低分结果。

## 离线制式对照

本版附带 `IC705-Fusion-P1-SSTV.html`，可以在桌面和手机浏览器离线查看。展开行查看双向对测、实际卡上收图和 15 种条件下的图像 PSNR。彩色 Robot 12、AVT 90 的默认与兼容格式分行，VIS 相同。可按台上已设置的 TOT 筛选。其他发射保护仍然有效。

若要复建该表，在包含 `SSTV-28.csv`、`SSTV-CHANNEL.csv` 和 `IC705-Fusion-P1-Album.zip` 的完整包目录运行下列命令。使用 Python 3.10 或更新版本并安装 Pillow。将第一项改为源码目录内脚本的实际路径，输出使用新文件名。

```sh
python3 IC705-Fusion-P1-Source/tools/fusion-interop/report.py --out my-sstv.html
```

脚本只读取可信的本地测试文件，不使用网络和电台。相册图片从 FAT32 测试镜像导出的文件读取，BMP 以像素相同的 PNG 内嵌。信道分数使用另一张合成测试图，不能据此比较不同真实照片的绝对视觉质量。
