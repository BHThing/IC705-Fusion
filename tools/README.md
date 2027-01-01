# 离线转换工具 · Offline conversion

直接打开 `docs/index.html`，或使用 Python 3.10 以上版本。新卡请优先使用最新版，历史版仅供回归对照。原厂 DAT、裸 BIN、磁盘镜像、源码 ZIP 或自行打包的 ZIP 不在支持范围内。工具没有写闪存、发射或连接电台的功能。

| 输入 | 可输出 |
| --- | --- |
| 1.1.0 公开版、1.2.0 至 1.2.7 的 Windows 完整包 | 对应原版 SD ZIP 或卡根目录 ZIP |
| P1、P2、P2.1 至 P2.6 原版 SD ZIP | 原版副本或去掉包装目录的卡根目录 ZIP |
| 本工具生成的卡根目录 ZIP | 逐字节还原原版 SD ZIP |

`IC705-Fusion-P1-NewCard.zip` 是单独的历史资料，布局和本工具生成的 CardRoot 不同。Station Desk 1.0.0 没有固件。文件改名不会改变指纹，重新压缩会改变指纹。

## 命令行

在仓库根目录执行以下命令。文件名按实际位置调整。没有 `--out` 参数时只验证，指定输出时拒绝覆盖同名文件。

```sh
python3 tools/convert.py IC705-Fusion-P2.6-SD.zip
mkdir converted
python3 tools/convert.py IC705-Station-Desk-Win64-v1.2.7.zip --format root --out converted
python3 tools/convert.py converted/IC705-Fusion-P2.6-CardRoot.zip --format sd --out converted
python3 tools/test_convert.py
python3 tools/test_convert.py --assets converted
```

卡根目录包只是去掉 `IC705-Fusion-P2.6-SD/` 这一层。请在电脑上解压，保留许可和文档，只将其中的 `IC-705` 复制到备用卡根目录。请使用 P2.6 的 `IC705-P2-Check.html` 复核 P2.6 卡，旧版要用各自版本的校验资料。

## 实现与复核

`releases.json` 存储可接受的完整输入指纹、SD ZIP 的定位信息、清单指纹和两种输出指纹。浏览器只在文件完全匹配后解析对应布局。Station Desk 完整包中以 ZIP Stored 方式保存了原始 SD ZIP。工具核对该 ZIP 以及清单中的 48 个文件，再改写 ZIP 目录名和偏移量，保持压缩数据、许可和所有二进制文件原样。输入限制为 40 MiB。

`docs/releases.js` 是供离线页面加载的相同数据。用 `python3 tools/check_site.py` 核对两个清单以及网页相对链接。工具不通过网络更新白名单，新增版本需要维护者在验证来源、实际清单、回转字节和二进制对应源码后更新两个文件。

The converter verifies an exact known ZIP before reading entries. It can extract the nested release from a supported Windows kit, remove one outer directory, or reverse that layout change without modifying firmware bytes. No files are uploaded. Run the tests above on Python 3.10+.

## 构建网页工具包

在项目根目录执行 `python3 tools/build_web.py dist/web`。输出目录应为新目录。生成的 `-Web.zip` 含相对链接、八个 HTML 页面与全部许可，可整体离线使用。`-Converter.html` 是内嵌脚本、样式与电台预览画面的单文件转换器，附属工具链接指向 GitHub Pages。编译前可运行 `python3 tools/check_site.py` 核对本地资源和发行指纹。

## 浏览器回归

`tools/test_web.py` 使用 Python Playwright 与 Chromium，仅启动临时回环 HTTP 服务。可在安装 Playwright 和 Chromium 的开发环境里运行下列命令。已有 Chromium 时，可以用 `--chromium` 指定可执行文件路径。

```sh
python3 -m pip install playwright
python3 -m playwright install chromium
python3 tools/test_web.py
python3 tools/test_web.py --assets /path/to/P2.6
```

不传目录时检查中英文、四种屏宽、预览切换和无效输入。带目录时使用该目录中的Fusion 发行文件 `IC705-Station-Desk-Win64-v1.2.7.zip`，在浏览器断网状态下完成 Windows 包 → 卡根目录包 → 原版 SD 包的下载和逐字节比对。如果目录中也有 `IC705-Fusion-P2.6-SD.zip`，脚本还会比对独立发行包。不会操作电台或存储卡。
