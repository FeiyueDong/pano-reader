# PANO 第三方组件说明

PANO 正式程序在笔记预览中链接以下第三方组件；Linux 使用发行版提供的动态库，
Windows 使用仓库脚本按需静态编译的库。

## MD4C

- 版本：0.6.0（Linux 发行版包；Windows 由 `scripts/fetch-md4c-windows.ps1` 以 MSVC 静态编译，
  安装到 `build/deps/md4c/usr`；开发头文件 `md4c.h`、`md4c-html.h`）
- 许可证：MIT
- 项目：https://github.com/mity/md4c
- 用途：将笔记 Markdown 解析为 CommonMark/GFM HTML，支持表格、删除线和 LaTeX 数学跨度。
- 源码中的 MIT 许可文本以上游仓库和发行版许可证文件为准。

## JKQTPlotter / JKQTMathText

- 版本：5.0.0git20251013-2（JKQTPlotter 发行包中的 `JKQTMathText` 子库）
- 许可证：LGPL-2.1-or-later
- 项目：https://github.com/jkriege2/JKQtPlotter
- 用途：公式离线排版，输出透明 ARGB 图像后嵌入 `QTextDocument`。仅链接
  `JKQTMathText6_RelWithDebInfo` / `JKQTCommon6_RelWithDebInfo`（Linux 为 `.so`，
  Windows 为脚本构建的 `.lib`），不链接绘图组件。
- 完整 LGPL 文本随发行包提供，通常位于
  `/usr/share/licenses/jkqtplotter/LICENSE`。

构建时默认在 `build/deps/jkqt/usr` 查找 JKQT 前缀；也可以通过 `JKQT_ROOT` 指向其他
已安装前缀。依赖准备脚本：Linux 用 `demo/markdown/tools/fetch-deps.sh`，Windows 用
`scripts/fetch-jkqt-windows.ps1` 与 `scripts/fetch-md4c-windows.ps1`。

## Qt

Qt 6（Widgets、Gui、Core、Pdf、Svg）按 Qt 自身许可证使用；本项目不修改 Qt 源码，
也不静态链接 Qt。

## Lucide 图标

`resources/icons/` 中的图标来自 Lucide，ISC 许可证与 Feather MIT 归属见
`resources/icons/LICENSE-lucide`。

## miniz

- 版本：3.1.0（随仓库提供于 `third_party/miniz/`）
- 许可证：MIT
- 项目：https://github.com/richgel999/miniz
- 用途：在正式笔记模块内直接写入 ZIP，不依赖外部 `zip` 命令或系统压缩库。
- 本地 `miniz_export.h` 仅定义空 `MINIZ_EXPORT`，用于静态链接；上游源码和许可证原文
  保存在同一目录。

## SARibbon

- 版本为 [v2.9.8](https://github.com/czyt1988/SARibbon/releases/tag/v2.9.8)，提交
  `26c8e0b22f904c23a0acbefb5b61f3358e1c47bb`。正式程序与可选
  `pano-ribbon-demo` 静态链接同一版本。依赖准备见 [README](../README.md#构建)。
- MIT 许可及 2020 czyt1988 版权声明原文见 [LICENSE-SARibbon](../demo/ribbon/LICENSE-SARibbon)。
  核对该标签的静态库构建清单及资源清单，随库编入的内容包括 SARibbon 控件、同仓库的
  SAColorWidgets 源码和内置主题及箭头、标题栏图形。上述目录与资源清单中未发现额外许可声明。
  示例程序及其素材、QWindowKit 和子模块未随 Demo 集成。
- Demo 的 PANO 命令图标继续使用仓库内现有资源及 Lucide 归属。
