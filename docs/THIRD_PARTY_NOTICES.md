# 第三方组件与许可

PANO 原创代码采用 [MIT](../LICENSE)，版权归 PANO contributors。第三方代码、图标、字体
及运行库按各自许可使用和分发。适用原文见[许可材料索引](../licenses/README.md)，与二进制
对应的源码见[源码说明](SOURCE_CODE.md)。

## SARibbon 与 SAColorWidgets

- SARibbon v2.9.8，固定提交 `26c8e0b22f904c23a0acbefb5b61f3358e1c47bb`。
  Windows 与 Linux 均静态链接。MIT，Copyright (c) 2020 czyt1988。
- 库中包含 SARibbon 控件、同仓库的 SAColorWidgets 和内置主题、箭头及标题栏图形。
  固定构建关闭 QWindowKit 和示例。原文按索引随包提供。
  [SARibbon 固定源码](https://github.com/czyt1988/SARibbon/tree/26c8e0b22f904c23a0acbefb5b61f3358e1c47bb)

## MD4C 与 md4c-html

- Windows 脚本默认构建 v0.6.0 静态库。Linux 验证机使用 Arch 的 `md4c 0.6.0-2`
  动态库。用于将 Markdown 转为 HTML。MIT，Copyright © 2016-2026 Martin Mitáš。
  [MD4C v0.6.0](https://github.com/mity/md4c/tree/v0.6.0)

## JKQTMathText 与 JKQTCommon

- 用于离线数学公式排版，链接 JKQtPlotter 中的这两个子库。Windows 脚本默认使用提交
  `9e9f0af8b140192e3de7ff866a0013e7da5e1e93` 静态构建。Linux 参考包为 Arch
  `jkqtplotter 5.0.0git20251013-2`，子库 SO 版本为 5.0.0。
  [Windows 固定源码](https://github.com/jkriege2/JKQtPlotter/tree/9e9f0af8b140192e3de7ff866a0013e7da5e1e93) ·
  [Arch 包](https://archlinux.org/packages/extra/x86_64/jkqtplotter/)
- LGPL-2.1-or-later，拟以 LGPL 2.1 分发这两个库。子库归属包括 Copyright (c) 2008-2024
  Jan W. Krieger 和源码注明的贡献者。静态组合的构建及重新链接材料按对应源码说明提供。
- JKQTMathText 可内嵌 XITS 和 Fira Math。Linux 已用库包含这两套资源，Windows 固定源码也带
  相应资源和许可，随包取舍以实际构建产物为准。两套字体均为 SIL OFL 1.1，原始版权声明、
  保留名称及完整许可分别见索引中的 XITS、Fira Math 原文。普通包仅需应用实际使用的两库
  及其中资源，绘图库、测试及示例无需收集。

## Qt 与 Qt PDF

- Qt Core、Gui、Widgets、Xml（Qt Base）和 Qt Svg，以及 Qt Pdf 均动态链接。
  本机 Linux SDK 的 Qt Base／SVG 为 6.12.0，Qt PDF 为 6.140.0。Windows 包的 Qt PDF
  独立版本须以实际 SDK 和 DLL 为准。
- Linux SDK 的模块 SBOM 将上述库列在 LGPL-3.0-only 等许可选项下，版权归 The Qt Company
  Ltd. 及其他贡献者。随包采用开源 LGPLv3 路线时提供 LGPLv3、GPLv3 原文、对应源码及必要
  通知。Qt 模块、被选插件与内嵌第三方代码各自的归属以实际 SDK 为准。
  [Qt 许可说明](https://doc.qt.io/qt-6/licensing.html)
- Qt PDF 包含 PDFium（Copyright 2014 The PDFium Authors）和 Qt 构建所用的 Chromium
  PDF 相关代码。实际 SDK 的 Pdf 模块 SBOM 和 Chromium PDF SBOM 记录 BSD、Apache 等具体
  第三方文本，包含构建所用的相关内嵌组件。实际 Qt 运行包还需核对平台及图像格式插件、
  ICU 等间接库和 Qt 自带的第三方代码。本机 Linux ELF 的 Qt PDF 间接依赖 Qt Network，
  一并按实际随包的 Qt Base 组件核对。
  [已收集的 Qt 第三方许可原文](../licenses/Qt/third-party/README.md) ·
  [Qt 第三方归属](https://doc.qt.io/qt-6/licenses-used-in-qt.html) ·
  [Qt PDF 许可](https://doc.qt.io/qtpdf/qtpdf-licensing.html)

## miniz 与图标

- miniz 3.1.0 源码随仓库编入，处理书籍包、书库备份及报告 ZIP。MIT 及各贡献者的原始
  版权声明见索引。PANO 的 `miniz_export.h` 将 `MINIZ_EXPORT` 定义为空，用于内嵌编译。
  [miniz 3.1.0](https://github.com/richgel999/miniz/tree/3.1.0)
- 命令图标取自仓库的 Lucide SVG 快照。快照的正式上游标签未记录，以 PANO 对应源码的
  `resources/icons/` 为准。保留 ISC 的 Lucide Icons and Contributors 版权和 Feather 衍生
  项的 Cole Bemis MIT 归属。已对照 Lucide 仓库的相同许可，并附 Feather 独立原文。
  PANO 的品牌 Logo 和应用 Icon 来自项目提供的 SVG。
  [Feather 许可原文](../licenses/Feather/LICENSE) ·
  [Lucide](https://lucide.dev/) · [Feather](https://feathericons.com/)

## 平台运行时

以实际包的 DLL、SO 和插件清单为准。Windows 的 MSVC 运行时采用相应工具链允许的再分发
文件及方式。Linux 根据实际依赖决定随包库和宿主依赖，并按来源包收集许可、源码义务与版本。
[Microsoft Visual C++ 再分发说明](https://learn.microsoft.com/en-us/cpp/windows/redistributing-visual-cpp-files)
