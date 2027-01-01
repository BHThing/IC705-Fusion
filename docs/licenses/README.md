# 许可与再分发 · Licensing

IC-705 Fusion 是一套包含多个授权来源的业余无线电项目。**完整 APP.BIN 含有禁止商业使用的 OpenDMR 文件，不能作为不受限制的 MIT 软件商用。** 发行包可供非商业学习、修改与测试，分发时须同时遵守所含各组件的许可。请保留版权、许可及第三方声明。

The combined APP.BIN contains OpenDMR files subject to a non-commercial use clause. The whole firmware is **not** MIT-only or OSI-licensed. File-specific terms take precedence. Distributions must keep all applicable notices and offer corresponding source where required.

- Fusion 自有新增代码、Station Desk 自有代码、站点与自有文档采用 [MIT](https://github.com/BHThing/IC705-Fusion/blob/main/LICENSE-MIT)。修改已有文件的部分遵循原文件的许可，第三方内容及生成物仍受各自条款约束。
- [ShackBox 代码](https://github.com/BHThing/IC705-Fusion/blob/main/radio/LICENSE)、[Open705 与 ShackBox 固件](https://github.com/BHThing/IC705-Fusion/blob/main/radio/firmware/LICENSE)、[组件清单](https://github.com/BHThing/IC705-Fusion/blob/main/radio/firmware/docs/LICENSES.md)、[来源说明](https://github.com/BHThing/IC705-Fusion/blob/main/radio/firmware/NOTICE.md) 和 [第三方声明](https://github.com/BHThing/IC705-Fusion/blob/main/radio/firmware/THIRD_PARTY_NOTICES.txt) 一并保留。上游清单涵盖更多可选组件，Fusion 实际内容以各版本 SD 清单为准。
- FreeDV 链接未经修改的 [codec2 1.3.0](https://github.com/BHThing/IC705-Fusion/blob/main/radio/firmware/src/third_party/codec2/)（[LGPL-2.1](https://github.com/BHThing/IC705-Fusion/blob/main/radio/firmware/src/third_party/codec2/COPYING)）。相应版本的源码包含库、应用及构建脚本。按 [构建说明](https://github.com/BHThing/IC705-Fusion/blob/main/radio/firmware/docs/FUSION-BUILD.zh.md) 准备工具及依赖后，可替换该库，重新构建 `firmware/src` 中的 `build/apps/FREEDV.BIN`。对该库的修改、重新链接和为调试此类修改而进行的逆向工程，按 LGPL 保留相应权利。
- [字体及 OFL 声明](https://github.com/BHThing/IC705-Fusion/blob/main/radio/firmware/tools/fonts/) 和 [Go 标准库许可](https://github.com/BHThing/IC705-Fusion/blob/main/station-desk/Go-LICENSE.txt) 随源文件提供。外部地图和传播数据不包含在项目授权中。使用 OpenStreetMap 时请保留 [© OpenStreetMap contributors](https://www.openstreetmap.org/copyright) 及 ODbL 署名。
- Icom、IC-705 及第三方产品名称仅用于说明适配关系。仓库不包含 Icom 原厂固件或 FPGA 镜像。没有厂商背书，不提供担保。使用人应自行确认当地许可和频率规定。
