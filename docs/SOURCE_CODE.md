# 对应源码与重新构建

PANO 正在准备首次正式分发。此页提供源码来源与交付办法。实际运行包须随附本页，
并填写该包对应的完整源码、依赖版本、下载地址、SHA-256 和必要构建材料。以下参考来源
帮助定位本机验证版，最终以二进制构建记录为准。

## 获取材料

| 组件 | 对应材料 |
| --- | --- |
| PANO | 从 [PANO Releases](https://github.com/FeiyueDong/pano-reader/releases) 同一发布项取得对应源码归档。归档包含全部 PANO 源码、资源、脚本、构建说明和用于构建的本地变更。预发布包若包含未提交修改，应归档实际输入。 |
| SARibbon | 固定源码 `26c8e0b22f904c23a0acbefb5b61f3358e1c47bb` 或脚本验证的 v2.9.8 归档。使用同一模式、SDK 和静态选项。 [上游归档](https://codeload.github.com/czyt1988/SARibbon/tar.gz/refs/tags/v2.9.8) |
| MD4C | Windows 默认使用 v0.6.0 归档和 PANO 的 MSVC 静态库脚本。Linux 按实际安装的发行版包记录 `PKGBUILD`、补丁、源归档及版本。 [上游 v0.6.0 归档](https://codeload.github.com/mity/md4c/tar.gz/refs/tags/v0.6.0) |
| Windows JKQT | 默认提交 `9e9f0af8b140192e3de7ff866a0013e7da5e1e93` 的完整源码、实际补丁及该包使用的构建脚本。 [固定源码归档](https://codeload.github.com/jkriege2/JKQtPlotter/tar.gz/9e9f0af8b140192e3de7ff866a0013e7da5e1e93) |
| Linux JKQT | 参考 Arch 二进制包 `5.0.0git20251013-2`。发布时从 [Arch 打包仓库](https://gitlab.archlinux.org/archlinux/packaging/packages/jkqtplotter) 固定到与实际二进制包对应的打包提交，收集 `PKGBUILD`、所指源码提交和全部补丁。若自行构建，提供实际源码、配置和补丁。 |
| Qt Base／SVG | 参考 Linux SDK 的 6.12.0 SBOM 给出 Qt Base `025bdad181de241e81bf853c8a2d7bf3d19261a9`、Qt SVG `883a58532078d003cefef0a549bfe9f885ce41f5`。其他平台、插件和 SDK 版本从其实际 SBOM 与构建记录确定。 [Qt Base 参考源码](https://github.com/qt/qtbase/tree/025bdad181de241e81bf853c8a2d7bf3d19261a9) · [Qt SVG 参考源码](https://github.com/qt/qtsvg/tree/883a58532078d003cefef0a549bfe9f885ce41f5) |
| Qt PDF／PDFium | Linux SDK 的 Pdf 6.140.0 SBOM 记录提交 `555d9ab0ed0b2d9e89f527b7511ac87d05b848c0`。上游发布标签 `v6.140.0` 的源码提交为 `e081473af432e2b09d17caa3ca3bffd45992a0bd`，Chromium 子模块为 `e2b413ea3e2dc3c533335e12297abfda95b26cfa`。从实际 Qt SDK 对应的扩展 Sources 或发行源码归档取得完整构建输入，并核对提交、补丁及内容。 [上游发布标签](https://github.com/qt/qtwebengine/tree/v6.140.0) · [Qt PDF 源码构建说明](https://wiki.qt.io/QtPDF_Build_Instructions) |
| miniz 与命令图标 | 见 PANO 对应源码中的 `third_party/miniz/` 和 `resources/icons/`。 |
| 其他库、插件和运行时 | 按文件记录具体来源、版本、许可、相关补丁及构建配置，按适用条款提供源码或再分发材料。 |

对需要提供源码的组件，计划将对应归档放在二进制同一发布位置或提供受控的等效下载，
并随包写明确切地址、哈希、适用平台和获取方式。确认收件人实际可取得完整材料。
Qt 的 PDF 扩展与 Qt Base 可能有不同版本号，均以相应库和 SDK 记录为准。
已收录的 [Qt 上游许可原文](../licenses/Qt/third-party/README.md)可用于核对版权与许可文本。

## 重建 Windows 静态 JKQT 组合

准备与发布包匹配的 x64 MSVC、Windows SDK、Qt SDK 和 CMake。PANO 对应源码归档
中的 `docs/build.md` 记录依赖准备，`scripts/fetch-jkqt-windows.ps1` 记录固定 ref、
生成器和 CMake 静态选项。

1. 用实际发布包记录的 JKQtPlotter 源码、补丁及 CMake 参数构建
   `JKQTCommon6` 和 `JKQTMathText6`，安装头文件与 Release 兼容的静态库。
   对修改版，使用该源码目录作为 CMake 的 `-S`，其余参数按发布记录重建，安装到独立前缀。
2. 在 PowerShell 将 `JKQT_ROOT` 设为该前缀，必要时用 `JKQT_COMMON_LIB` 和
   `JKQT_MATHTEXT_LIB` 指定导出的库名。准备与发布对应的 SARibbon、MD4C 和 Qt。
3. 从完整 PANO 源码树重新配置 xmake 为 Windows x64 Release 并构建。
   验收时用带可识别兼容修改的 JKQT 验证实际链接并运行公式预览，记录可重复的操作和产物。
4. 按所选 LGPL 2.1 第 6 条随发布提供可用的重建和重新链接材料。完整 PANO 对应源码、
   必要脚本、库源码、构建说明与依赖配置须足以由接收者重新生成修改版组合程序。
   若核验发现还需要对象文件或其他材料，应随对应发布项一并补齐。

Windows 验证已获用户确认。静态 JKQT 的修改版重建、运行结果及对应材料的交付另行记录。
[LGPL 2.1 原文](../licenses/JKQtPlotter/LICENSE)

## 动态库替换与分发

Qt 平台库和 Linux JKQT 使用动态链接。应在候选运行包内验证可使用用户提供的 ABI 兼容
修改版动态库，并提供相应源码、声明、许可原文及适用的安装信息。启动入口应允许用户按
文档用兼容库替换随包库。不得用签名绑定、程序限制或额外使用条款阻止替换或为调试这些
修改进行的逆向工程。Qt LGPLv3 的具体要求按实际发布组合核对。
[Qt 的 LGPL 分发说明](https://www.qt.io/development/open-source-lgpl-obligations) ·
[LGPLv3 原文](../licenses/Qt/LGPL-3.0-only.txt) · [GPLv3 原文](../licenses/Qt/GPL-3.0-only.txt)
