# Phase 4.3.2.2 实施记录

## 基线及品牌资源

工作基线为 `main` 的 `f3c39aea0db8921b749a3b676cc3c8db3283eca5`。
开始时工作树已有第 26 阶段计划与用户提供的 `resources/pano-logo.svg`、`resources/pano-icon.svg`。
计划原样保留。两份 SVG 分别移动至 [pano-logo.svg](../../../resources/branding/pano-logo.svg)
和 [pano-icon.svg](../../../resources/branding/pano-icon.svg)，移动前后 SHA-256 一致。
XML 使用路径绘制字标和图形，未发现文字字体或外部引用，Qt SVG 能直接解析两份文件。

Qt 正式入口在主窗口创建前从 `:/branding/pano-icon.svg` 设置应用图标，主窗口继承该图标。
欢迎页使用原色图标及现有 PANO 标题，关于窗口继承窗口图标并保留项目主页、许可范围、
`Version` 软件版本和 Qt 版本。完整 Logo 用于项目首页及用户手册。品牌图标独立于
`IconManager` 的命令着色。Linux 可从运行包取得独立 SVG。

Windows 正式目标注册 `resources/branding/pano-icon.rc`，包含七尺寸 ICO。Windows EXE 资源
只提供图标，软件版本仍由 `VERSION` 构建产生。ICO 保存为普通构建所需文件，以下命令记录
本次生成方法。在仓库根目录执行，更新 ICO 后重新编译 Windows 正式目标及其资源。

```bash
tmp=$(mktemp -d)
for size in 16 24 32 48 64 128 256; do
  rsvg-convert --width "$size" --height "$size" \
    resources/branding/pano-icon.svg --output "$tmp/$size.png"
done
magick "$tmp/16.png" "$tmp/24.png" "$tmp/32.png" "$tmp/48.png" \
  "$tmp/64.png" "$tmp/128.png" "$tmp/256.png" -alpha on resources/branding/pano-icon.ico
```

## 帮助入口

**文件 → 帮助** 有用户手册、快捷键、诊断信息、开源许可、项目主页和关于 PANO。
本地入口从 `applicationDirPath()` 解析，通过 `QUrl::fromLocalFile()` 交给系统打开。
手册依次查找 `docs/user/index.html`、`docs/user/README.md`，许可依次查找
`docs/THIRD_PARTY_NOTICES.md`、根 `LICENSE`。无法找到或系统拒绝请求时列出尝试的路径和
手动打开方式。系统成功接收请求之后的格式关联与显示行为仍需实机验证。联网入口由用户
点击触发。快捷键提示核对了 QAction 和画布行为，诊断命令沿用现有内容。

## 文档及运行包

[项目首页](../../../README.md)面向使用者，操作集中在[用户手册](../../user/README.md)。
[构建指南](../../build.md)汇集依赖、正常构建、可选目标和诊断命令。
[更新记录](../../../CHANGELOG.md)从 0.1.0 开始，发布日期和支持范围尚待候选包验收。
历史计划、截图及 Demo 保留，Ribbon Demo 的构建链接指向新指南。
[开发约定](../../../AGENTS.md)保留当前的数据保护、构建和验证边界。

[运行包规范](../../release.md)记录 Windows x64 与 Linux x86_64 的独立 ZIP、顶层目录、
文件收集规则、[启动说明模板](../../release-readme.txt)及本地脚本要求。Linux 参考 Arch Linux
x86_64，后续核对宿主 ABI、运行库、Qt 插件和启动相对路径。当前 ELF 的搜索路径包含构建 SDK
和 JKQT 前缀，需要在下一阶段部署时处理。正式包排除本机数据、开发和测试产物。实际依赖
部署、程序 ZIP、安装器、发布脚本、标签和远程发布属于后续阶段。

本轮暂无真实界面截图。待用户提供书库、阅读、标注、笔记编辑、阅读报告及深色主题等代表
场景后，可放入 `docs/images/`，再加入手册或项目首页的发布引用。

## 许可与对应源码

[第三方组件](../../THIRD_PARTY_NOTICES.md)、[许可材料索引](../../../licenses/README.md)与
[对应源码说明](../../SOURCE_CODE.md)给出了仓库和包内位置。根 MIT 原文保持原样。
已逐字节对照固定上游版本与本机材料中的 SARibbon、MD4C、JKQT、两套内嵌数学字体和 miniz
原文。Lucide 与 Feather 使用已有归属。核对了 SARibbon 与 SAColorWidgets 静态构建范围、
Windows MD4C 与 JKQT 脚本，以及 Linux ELF 实际依赖。Qt Base／SVG 6.12.0 与
Qt PDF 6.140.0 从 Linux SDK 的 SO 元数据和 SBOM 分别确认，Qt PDF 的 PDFium／Chromium
归属从同 SDK 的构建 SBOM 定位。Qt LGPLv3、GPLv3 原文来自参考 Qt Base 提交。

Windows 静态 JKQT 仍需按 LGPL 2.1 验证使用兼容修改版重新构建，并交付可实际取得的
对应源码及必要材料。Linux 动态 JKQT、双平台 Qt 动态库仍需完成替换验证、确定实际库及
补丁来源。应随实际发包收集 Qt SDK 的模块、平台及图像插件、PDFium／Chromium PDF
通知和间接运行时许可。Arch 参考 JKQT 的发行版打包提交及补丁、Windows 的 Qt PDF
二进制来源、MSVC 再分发文件范围，均须随真实包锁定。当前工作可进入打包开发，
正式分发要等这些材料以及实机验收落实。

## 实际验证

- Arch Linux x86_64、GCC 16.2.1、xmake 3.1.3、Qt Base 6.12.0 正式 Release
  `xmake -j4` 通过，配置关闭测试、工具和三个 Demo。正式程序 `--version` 返回
  `PANO 0.1.0`。首次编译发现帮助入口调用了不存在的提示方法，改用 Qt 的消息框后通过。
  构建过程仍可见此前记录的 `MainWindowOpen.cpp` GCC 优化警告。
- 在临时目录用正式应用模块和同一 qrc 做无截图、非视觉的 Qt 离屏检查。执行目录与含空格和
  中文的程序目录不同，确认无书库时帮助可用。截获本地与项目 URL，核对 HTML 优先、
  Markdown 回退、许可说明优先、根许可回退、缺失文件提示和用户主动点击后才打开项目主页。
  关于窗口的图标、软件版本、Qt 版本及现有诊断、快捷键入口也通过检查。
- 两份 SVG 的 XML 和 Qt SVG 解析通过，确认原文件 SHA-256 未变。ICO 检查通过，
  包含 16、24、32、48、64、128、256 像素。用 Linux 的 LLVM 资源工具编译 `.rc` 并检查
  COFF，得到七个图标和一个图标组。MSVC 的正式 EXE 编译与属性、任务栏和窗口图标留待
  Windows 候选验收。
- 检查了 21 份 Markdown 中的 116 个仓库相对链接及计划运行包内的 57 个离线链接。
  文档、资源路径以及 `git diff --check` 均通过。
  未跑全套探针和性能测试，未进行真实桌面、DPI 或视觉验收。数据协议和两套版本均未变更。

## Windows 反馈与许可补充

用户确认本阶段 Windows 验证通过，真实界面截图由用户后续提供。静态 JKQT 修改版重建和
实际运行包的组件清单、再分发方式及对应源码交付按候选包记录。

按固定来源重新核对了 SARibbon、MD4C、JKQT、XITS、Fira Math、miniz、Lucide 和 Qt
的已有许可原文，新增 Feather 单独许可及 Qt Base、Qt PDF、ICU 等上游材料。Qt PDF 从
发布标签锁定 Chromium 子模块，已对照本机 Linux SDK 的 PDF 构建 SPDX 清单核验八组
共用许可文本。实际候选包依据对应 SDK 的二进制、插件和清单收集许可材料。
[许可索引](../../../licenses/README.md) · [Qt 第三方原文](../../../licenses/Qt/third-party/README.md)
