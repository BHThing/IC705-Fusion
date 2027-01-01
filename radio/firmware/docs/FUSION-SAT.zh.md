# IC-705 Fusion P2.3　卫星接收资料准备

电脑运行 `fusion_sat.py`，生成电台能读取的星历与下行表。需要 Python 3.10 或更新版本，无需安装第三方库。不连接电台，不上传位置、呼号或网格。程序不会跟踪上行、开 PTT 或改变电台设置。

**请先校准电脑时间。** 文件包不附会过期的在用星历。示例 `SATS.TXT` 来自 [ShackBox 的接收表](https://github.com/bwattendorf/ShackBox/blob/ea29bfb51d4a030956f44b8b4005d5f9e6f81801/firmware/docs/sat/SATS.TXT)，提供 8 颗卫星的 9 条下行接收示例。频率表里有写，不代表该星仍在轨工作或当天开启相应模式。出门前查看 [AMSAT 状态](https://www.amsat.org/status/)和运营方的公告，留意通联窗口、启用模式和使用条件。

## 直接生成

在电脑上解压卫星工具包，在 `fusion_sat.py` 所在目录打开终端。Windows 可将 `python3` 换成 `py -3`。在完整源码中运行则先进入 `firmware/tools`，程序会在 `../docs/sat` 找到示例。

```sh
python3 fusion_sat.py --source amsat --out SAT-READY
```

默认保留下行表中的所有条目。`SAT-READY` 必须是电脑上**尚不存在**的新目录。第二次用新的目录名，旧文件不会被替换。想先核对结果，可将 `--out SAT-READY` 换成 `--check`。每次指定 `--source` 只向选定的公开服务器发出一次 HTTPS 请求，不会悄悄切换服务。

| 只需要这些接收资料 | 生成命令 |
|---|---|
| SO-50 | `python3 fusion_sat.py --source amsat --only SO-50 --out SO50-RX` |
| 国际空间站两条示例 | `python3 fusion_sat.py --source amsat --only 25544 --out ISS-RX` |
| 国际空间站语音或 SSTV 活动的 145.800 MHz 接收示例 | `python3 fusion_sat.py --source amsat --only "ISS voice" --out ISS-VOICE` |
| SO-50 和空间站中继器 | `python3 fusion_sat.py --source amsat --only 27607 --only "ISS rptr" --out TWO-RX` |
| 改用 CelesTrak 业余卫星分组 | `python3 fusion_sat.py --source celestrak --out SAT-ALT` |

英文名称匹配不区分大小写。按 NORAD 编号筛选会保留同一卫星的多条不同接收频率。生成的 `TLE.TXT` 只写一次该星的轨道，两条下行分别列在 `SATS.TXT`。

## 已有星历或想自选频率

```sh
python3 fusion_sat.py --tle nasabare.txt --check
python3 fusion_sat.py --tle nasabare.txt --table MY-SATS.TXT --out MY-RX
```

`--tle` 读取本地的二行或三行 TLE 文本，全程离线。可在电脑上先保存 [AMSAT 公共星历](https://www.amsat.org/tle/current/nasabare.txt) 或 [CelesTrak 业余卫星 TLE](https://celestrak.org/NORAD/elements/gp.php?GROUP=amateur&FORMAT=tle)，再分组挑选。不要频繁重复向同一数据源请求相同内容。

可复制示例表另存为 `MY-SATS.TXT`。每行依次填写编号、下行频率 MHz、模式、可选的短名称。以 `#` 开头的行是注释。

```text
27607 436.795 FM SO-50
25544 145.800 FM ISS voice
```

- 支持 FM、USB、LSB、CW 和 AM，频率最多 6 位小数。工具按通用开发版的接收范围检查，允许 0.030 至低于 200 MHz，或 400 至低于 470 MHz。实际能力以电台为准。
- 名称使用 1 至 15 个可打印 ASCII 字符，避免截断。不要重名，也不要重复同一编号、同一频率和模式。输出最多 24 条。名称可省略，缺省使用 NORAD 编号。
- 工具检查两行的编号、校验和、历元、必要轨道字段和范围。每个编号使用最近的有效历元。检查时间按 UTC 计算，历元最多早于检查时间 7 天或晚于检查时间 1 天。缺少任何选定卫星的有效记录时不生成文件。
- 若遇 HTTP 错误、服务器返回网页或缺少某颗卫星，可改用另一个来源，或用 `--only` 选择有可用星历的记录。若时钟有误先校时，请勿直接改动星历日期。

## 上卡和接收

1. 打开电脑端新目录的 `CHECK.zh.txt`，核对来源、检查时间、各星历元和建议更新期限。每次出行前建议重新生成。`TLE.TXT` 上限 48 KiB，`SATS.TXT` 上限 8 KiB。
2. 正常关机取卡，先在电脑上备份旧 `IC-705/SAT`。将新目录 `IC-705/SAT` 内的 **TLE.TXT 和 SATS.TXT 两个文件一起**复制到卡上的同名目录。勿覆盖其他程序或设置。卫星应用读取 `IC-705/SAT`。安全弹出后插卡。
3. 核对电台 UTC、GPS 位置、固定位置或台站网格。P2.3 主菜单原生页支持用网络时间或手动时间预览。顶部显示 NTP 或 MAN 时为估算，TRACK 仍需 GPS 时间。失去 GPS 时间后会解除跟踪。保持发射关闭，进入**菜单 → 扩展 → 卫星**。核对名称、升起时间与最高仰角。点一行选中目标，再点 **跟踪**。模拟器示例是接收测试，不能作为实际卫星工作状态的证据。
4. 单机跟踪下行频率时不能同时运行另一个卡上应用。用 SSTV 收图时请按实际活动安排，手动切换接收应用和频率。退出卫星页会停止多普勒跟踪，保留最后的接收频率。请勿在下行频率按 PTT。
