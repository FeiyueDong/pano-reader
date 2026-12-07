# PANO

PANO 是一款本地优先的 PDF 阅读与标注工作区。它把 PDF 视为只读源文件，在独立的书库
目录中保存标注、阅读状态和 Markdown 笔记；不依赖账号、云端或网络。

当前版本已完成 Phase 4.2.2 的书库与阅读器性能优化。正式主窗口使用 SARibbon 紧凑三行布局，保留系统原生标题栏。
Ribbon 提供文件、书库、阅读、标注、笔记五个页面，与下方多文档工作区联动。
笔记编辑器使用 MD4C + JKQTMathText 渲染 Markdown/公式，提供两栏预览、格式工具栏、
查找、字号持久化和笔记/树导出；笔记可以生成连续阅读文档并通过 ZIP 携带真实图片。
阅读器保留独立 `Note` 模型与 `NoteTree`。正式标注文件写入 schema 4，
可读取合法 schema 3。首次实际修改旧标注前需要确认并保留原文件备份。

Phase 4.0.1 在阅读器中加入文本波浪线、单向/双向箭头、折线和多边形，新增可编辑的
“格式”面板、工具快捷颜色、整书旋转菜单和笔记菜单。正式标注协议统一为
`annotations.json` schema 3；旧 schema 1/2 文件只读拒绝，不自动迁移或降级。
格式面板修改只作用于当前选中对象，不改变工具默认样式。

Phase 4.0.2 统一了四套主题的调色板与控件样式，当时的阅读器工具栏把标注工具按文本、线、
形状和画笔拆分成分组按钮，左键沿用上次工具、箭头切换成员，并记住上次选择。工具
快捷颜色改为带工具形状预览的七槽网格，支持按槽位编辑且允许重复颜色。选中对象时
顶部属性栏不再直接修改对象，而是显示提示并打开右侧“格式”面板。书库封面卡片加宽，
减少标题截断。主题切换不再按比例累乘所有控件字号。

Phase 4.0.1.1 修复折线/多边形的多顶点事件与中间预览、箭头端点即时更新、格式面板
字段适用性、统一几何校验、快捷颜色槽位和 schema 3 读取。折线与多边形现在支持
双击/Enter 完成、Backspace 撤销顶点、Esc 取消；格式面板按类型隐藏无效属性并保留
未显示字段的精确值；快捷颜色按槽位编号编辑，允许不同槽位使用相同颜色。正式标注
协议只接受 schema 3，schema 1/2 仍会拒绝读取并保持文件不变。

Phase 3.3.1 进一步修复了报告与摘录的目标安全问题：文本/区域摘录只有在目标笔记确认
后才写入草稿和附件；编辑器在保存后按稳定 ID 重新同步；报告来源页改为正确的 0-based
映射；深层标题不再被压平；阅读窗口可安全切换整书/分组/单篇范围，刷新采用候选快照；
ZIP、目录和 JSON 导出不再静默覆盖；正式报告目录带内部归属标记，未标记旧目录不会被
自动删除。

本阶段继续坚持草稿生命周期与数据安全：编辑器草稿不再被自动保存、切换标签或主窗口
保存隐式提交；只有显式保存或关闭时选择的“保存”才以一次原子写入发布 Note、关联、
笔记树和必要标注。取消定位笔记不会留下 NotePoint、树节点或撤销项；未提交图片按草稿
归属清理。资源路径、导出目标、同名分组、虚拟根节点和双向关联也已收紧。
Phase 0 的 PDF Demo 和 Phase 3.0 Markdown Demo 归档在 [`demo/`](demo/)，由根工程
选项按需构建，默认不参与正式构建。

![笔记树](docs/development/log/phase3.2.1-note-tree.png)

![笔记编辑器](docs/development/log/phase3.2.1-note-editor.png)

![阅读笔记报告](docs/development/log/phase3.3.1-review.png)

![阅读器](docs/development/log/phase2.2-layout.png)

## 功能

- 书库与书籍：创建、打开和关闭书库。批量拷贝或映射导入 PDF，按 SHA-256 识别重复内容，
  逐本记录处理结果。可编辑书名、作者、年份、备注和封面，并从已校验 PDF 提取书名与作者。
- 组织：多级书架、标签、显式阅读状态、最近阅读、收藏和回收站。搜索书名、作者、标签
  与备注，可组合筛选并按出版年份等字段排序。封面和列表视图通过 Ctrl/Shift 多选，可批量
  修改标签、状态、书架和收藏，或批量打开、移入回收站、恢复与永久删除。
- 阅读：单页、连续单页、双页、连续双页四种布局；固定比例/适合宽度/适合页面缩放；
  0/90/180/270 旋转；首页单独、页间距、滚轮翻页；滚动时按可见面积选择当前页。
- 导航：统一导航入口；目录、缩略图、搜索、标注、书签和页码跳转共用页内定位；Alt+←/→
  前进/后退；全屏 F11；阅读锚点随窗口/侧栏变化保持。
- 标注：文字高亮/下划线/删除线，直线、矩形、椭圆、铅笔、荧光笔、对象橡皮；文字选区按
  行合并，减少词间空隙；直线/矩形/椭圆支持五种线型和描边开关。
- 智能选择：选择工具单击文字进入文本选择，拖动空白框选区域；Ctrl 强制框选，Alt 强制
  文本选择。文本和区域选区显示贴近选区的浮动操作条；支持文字/区域右键菜单。
- 搜索与书签：Ctrl+F 全文搜索，匹配项逐步出现，可立即跳转。点击“停止”保留当前
  匹配项，状态会标明搜索尚未完成。临时高亮不写入标注。Ctrl+B 添加书签，书签独立
  保存、重命名、排序和删除。
- 文本高亮与区域高亮独立。直接绘制和选区菜单使用同一套区域高亮预设。便签在页面上
  标记笔记位置，通过现有编辑器显式保存。截图笔记按实际页面坐标渲染单页区域，可新建
  或追加笔记。编辑器截图追加到发起操作的草稿。
- 页面可放置文本框、图片和链接。文本框支持多行纯文本和独立文字样式。图片可从本地文件
  导入或从剪贴板粘贴，随书保存。链接可保存 HTTP/HTTPS 网页和受支持的本地文件路径，
  通过双击或右键明确打开。
- 阅读界面采用 Ribbon、文档标签和共享状态栏。快捷颜色和工具样式按当前工具显示，
  已选标注通过右侧格式面板编辑。左侧保留目录、缩略图、书签和查找页。
- 阅读交互：页码输入 + 上一页/下一页；非连续布局滚轮翻页、组语义和反向定位；页按钮
  与 PageUp/PageDown 语义分离；全屏 F11/右上角退出；统一 Esc 分层；导航历史记录真实
  出发点；大文档打开计时探针。
- 阅读稳定性：缩略图按可见范围异步加载，缓存命中直接显示，失败有限重试。不透明度修改
  防抖提交。全屏查找先恢复全屏外查找面板。
- 独立笔记与笔记树：笔记拥有稳定的独立 ID、标题和 Markdown 正文；可放在书库根分组
  或多级笔记树中，也可与一个标注建立可选的一对一关联。右侧笔记页提供新建笔记/分组、
  重命名、移动、排序、删除、关联/解除关联和精确定位；独立非模态编辑器绑定
  `book_id + note_id`，支持保存继续、确定关闭、取消和关闭前保存提示。
- 数据安全：笔记草稿在保存成功前不写入正式文件，取消或丢弃不会留下半成品对象；
  外部修改 `annotations.json` 时拒绝覆盖并保留草稿；导出拒绝覆盖、符号链接和书库内部
  目标；Markdown 图片仅允许书库内普通文件并限制大小。
- 笔记内容：使用 MD4C（CommonMark/GFM）和 JKQTMathText 离线渲染 Markdown、表格、
  删除线、行内/显示公式、矩阵与分段函数；图片和区域截图保存在书库 `assets/`。编辑器
  支持格式工具栏、预览查找、字号持久化、保存继续/确定/取消，草稿在保存成功前不写入
  书库。笔记树支持按标题/正文过滤，并可将当前笔记导出为 Markdown、按树层级导出全部
  笔记或导出 JSON；Markdown 导出仅复制相应笔记实际引用的本地图片。
- 阅读笔记：右栏提供“阅读笔记 / 笔记总览”，按书、分组或单篇笔记生成连续 Markdown；
  整书报告发布到 `export/report/report.md`，分组/单篇使用临时报告；支持目录、查找、
  字号、刷新、过期提示，以及携带真实资源的 ZIP 导出。文本/区域摘录可直接新建或追加
  到笔记，区域图片只复制实际资源。
- 工具预设：每个工具独立保存颜色、线宽、线型、描边、填充、透明度和混合模式；新建
  标注不受其他工具或旧标注影响。设置窗口修改按工具暂存，应用/确定才写入。
- 书库界面：书库 Ribbon 提供书籍、组织、源文件和视图命令，可通过右键和详情区调用常用
  操作。Ctrl+F 聚焦书库搜索。搜索框旁的“筛选”可展开组合条件，收起后保留已选条件并显示数量。
  三栏界面提供导航、选择摘要，以及按需读取标注与笔记数量。封面优先加载
  当前视口。普通浏览使用已读取的书库信息，外部文件变化可通过数据检查查看，源文件
  在正式打开时重新校验。
- 工作区：书库标签页 + 可关闭的阅读标签页；每个标签独立保存阅读状态、阅读锚点和撤销
  历史。打开书籍时，加载标签显示源文件校验进度。校验期间可继续使用其他标签，关闭
  加载标签可取消请求，校验失败可检查源文件后重试。
- 橡皮：按住拖动连续擦除对象，半径 4–25 px 可调，一次拖动一步撤销；关联笔记的标注
  默认跳过，需通过标注列表或右键菜单显式处理笔记。
- 可靠性：`QSaveFile` 原子写入、书库单实例锁、外部修改检测、源 PDF 哈希校验；永久删除
  使用隔离目录和恢复标记，失败可回滚。
- 外观：四套主题（现代浅色、经典、暖色、现代深色），界面字体与标注默认样式可调。

主题示例：

| 暖色 | 现代深色 |
| --- | --- |
| ![暖色主题](docs/development/log/phase1-theme-warm.png) | ![深色主题](docs/development/log/phase1-theme-dark.png) |

## 环境

- C++20 编译器（Arch Linux / GCC 16 上长期验证；Windows 上使用 MSVC）
- Qt 6.12 或更新的 Qt Widgets、Qt PDF、Qt SVG（图标着色）、Qt Xml（JKQTCommon 依赖）
- xmake 3.x，SARibbon v2.9.8 静态库（依赖准备使用 CMake，Linux 使用 Ninja）
- MD4C 0.6、JKQTMathText，以及随源码提供的 miniz 3.1.0（ZIP 导出；见
  [`docs/THIRD_PARTY_NOTICES.md`](docs/THIRD_PARTY_NOTICES.md)）
- Linux 或 Windows 桌面环境；Linux 上 MD4C/JKQT 来自发行版包，Windows 上两者
  都需要用仓库脚本以 MSVC 构建一次（见下文“环境”与 Windows 构建说明）

本项目使用 Qt 6 SDK 的 `QtWidgets` 与 `QtPdf`。系统 Qt 的 PDF 版本不一致时，请显式
指定 Qt SDK 前缀。

## 构建

根目录 `xmake.lua` 是仓库唯一正式构建入口。先使用与 PANO 相同的 Qt 6 SDK
和编译模式准备 SARibbon，脚本会核对固定版本归档的 SHA-256。

```bash
qt=/path/to/Qt/6.x.y/gcc_64
scripts/fetch-saribbon-linux.sh "$qt" debug
xmake f -c -m debug --qt="$qt" \
  --build_tests=n --build_tools=n --build_demo=n --build_markdown_demo=n --build_ribbon_demo=n
xmake -j4
```

Windows MSVC x64 使用下列命令准备 SARibbon Release 库。CMake 会选择本机的
Visual Studio 生成器；使用 Visual Studio 2026 时需要 CMake 4.2 或更新版本。

```powershell
$qt = 'C:\Qt\6.x.y\msvc2022_64'
powershell -ExecutionPolicy Bypass -File scripts\fetch-saribbon-windows.ps1 -QtDir $qt -Mode Release
```

静态库安装到 `build/deps/saribbon/<平台>-<架构>-<模式>/install`。可用
`SARIBBON_ROOT` 指向自备的 v2.9.8 静态安装。库与应用须匹配 Qt SDK、编译器、架构和模式。
自备库使用上游 CMake 并关闭 QWindowKit。Windows Release 使用 `/MD`，Debug 使用
`/MDd`，后者也需要匹配的 MD4C 和 JKQT 库。切换 SDK 或编译器后，使用 Linux
`--rebuild` 或 Windows `-Force` 重建对应前缀。正常 xmake 构建只查找并链接本地库。

默认只构建 `pano-reader` 及其内部静态库；测试探针、性能诊断和三个 Demo 都需要显式开启。
正式程序的笔记功能还需要 MD4C 和 JKQTMathText。默认在 `build/deps/jkqt/usr` 查找 JKQT、
在 `build/deps/md4c/usr` 查找 MD4C；也可用 `JKQT_ROOT` / `MD4C_ROOT` 指向别的前缀。
Linux 上首次准备可运行：

```bash
demo/markdown/tools/fetch-deps.sh
```

该脚本只准备本地依赖，不参与默认构建；缺少依赖时构建会明确失败。

Windows 上没有对应的发行版包，MD4C 与 JKQT 都需要用 MSVC 准备一次；两个脚本都可以
重复执行，已装好时直接跳过，`-Force` 强制重建。

JKQTMathText / JKQTCommon（下载固定版本的 JKQtPlotter，只编译项目需要的两个静态库）：

```powershell
powershell -ExecutionPolicy Bypass -File scripts\fetch-jkqt-windows.ps1 -QtDir $qt
```

脚本从 `.xmake\windows\x64\xmake.conf` 读取 `--qt` 配置（也可用 `-QtDir` 显式指定），
安装到 `build\deps\jkqt\usr`。两个库名在 Linux 与 Windows 上一致（都带 `_RelWithDebInfo`
后缀），因此 xmake 目标共用同一套链接名。

MD4C 0.6（下载 v0.6.0 源码，只用 `cl.exe` 编译三个 .c 文件）：

```powershell
powershell -ExecutionPolicy Bypass -File scripts\fetch-md4c-windows.ps1
```

安装到 `build\deps\md4c\usr`（`include\md4c.h`、`include\md4c-html.h`、
`lib\md4c.lib`、`lib\md4c-html.lib`），xmake 默认就在这里查找，`MD4C_ROOT` 可指向别的前缀。
脚本直接调用 `cl.exe` 并以 `/MD` 编译，因为 MD4C 自带的 CMakeLists 在 MSVC 下把 CRT
强制改成 `/MT`，与 xmake 目标的 `/MD` 混链会留下堆不一致的隐患。两者都不再通过 xmake
包管理器隐式下载。ZIP 使用仓库内 `third_party/miniz`，无需外部 `zip` 命令或 DLL。

`--qt` 必须指向包含 `QtWidgets`、`QtPdf` 的 Qt 6 SDK 前缀；如果系统 Qt 的 PDF
部件版本不一致，自动探测可能选错 SDK，因此建议显式传入。

可执行文件位于 `build/linux/x86_64/debug/pano-reader`（Linux）。发布构建把
`-m debug` 换成 `-m release`。

Windows 上的配置与构建（PowerShell，先执行过上面的 SARibbon、MD4C 与 JKQT 脚本）：

```powershell
xmake f -c -p windows -a x64 -m release --qt="$qt" `
  --build_tests=n --build_tools=n --build_demo=n --build_markdown_demo=n --build_ribbon_demo=n
xmake -j4
```

可执行文件位于 `build\windows\x64\release\pano-reader.exe`。

### 可选测试、诊断与 Demo

五个独立选项默认均为 `n`；只有显式启用时才包含对应局部 xmake targets。切换选项后
建议先执行 `xmake f -c`，避免旧配置和目标缓存残留。

```bash
# 功能回归探针
xmake f -c -m debug --qt=/path/to/Qt/6.x.y/gcc_64 --build_tests=y --build_tools=n
xmake -j4
# 探针源文件位于 tests/

# 性能诊断（先准备与 Release 匹配的 SARibbon）
xmake f -c -m release --qt=/path/to/Qt/6.x.y/gcc_64 --build_tests=n --build_tools=y
xmake -j4
```

Release 性能测量使用 `pano-open-timing`。它通过离屏视口运行正式路径，使用
只读输入 PDF、临时书库和独立配置，并输出 JSON。正式程序默认关闭这些诊断。

```bash
mkdir -p build/performance
build/linux/x86_64/release/pano-open-timing /path/to/book.pdf \
  --target 5 --runs 3 --steps 120 --timeout-ms 20000 --output build/performance/book.json

# 生成合成 PDF 并按 P01–P08 运行。需要 Python 3.9 或更高版本。
python3 tools/run_performance.py build/linux/x86_64/release/pano-open-timing
```

- `--scenario reader|library|exchange` 选择阅读会话、书库或归档。
  `--books` 控制映射书籍或标签数，`--annotations`、`--dense` 和 `--notes`
  控制正式阅读模型规模。目标页以 0 为起点。用 `--help` 查看上限和默认值。
- 默认结果打印到标准输出。单次指定的输出文件须尚不存在。批量脚本为每次执行创建
  独立的 `build/performance/<run-id>/`，记录样本、工况、提交、构建和环境信息。
  输入 PDF 始终只读，结果不保存其路径或正文。失败原因可能含临时路径，提交前需脱敏。
- 首屏须收到目标页有效图像并实际参与视口绘制。超时会返回失败并保留已测阶段，
  缺失值记为 null。渲染请求计时涵盖 Qt 排队至 PANO 收到结果。离屏绘制耗时不用于
  推算桌面 FPS。系统页缓存未清理。详细口径见 [性能诊断开发记录](docs/development/log/phase4.2.1-results.md)。
- 打开诊断分别记录加载反馈、会话可用、目标页首栅格与首绘。书库诊断分别记录搜索结果
  可用时间与当前视口封面就绪时间。`--compare-native-search` 可将 `--search` 的完整结果
  与 Qt 原生搜索逐项比较。此对照需要较长的超时。批量脚本的 `--skip-search` 可让 P02
  只测打开与阅读操作。
- `pano-pdf-timing` 继续用于 Qt PDF 的同步加载、页几何和首页渲染对照。
  `PANO_OPEN_TIMING=1` 仍可开启正式应用已有的文本打开日志。

```bash
# Phase 0 PDF Demo（targets 以 pano-demo- 开头）
xmake f -c -m debug --qt=/path/to/Qt/6.x.y/gcc_64 --build_demo=y --build_markdown_demo=n
xmake build -j4 pano-demo-reader

# Phase 3.0 Markdown Demo（需先准备 MD4C / JKQTMathText）
xmake f -c -m debug --qt=/path/to/Qt/6.x.y/gcc_64 --build_demo=n --build_markdown_demo=y
xmake build -j4 pano-markdown-demo
```

Markdown Demo 依赖准备与详细说明见 [`demo/markdown/README.md`](demo/markdown/README.md)。
Ribbon 技术验证 Demo 由 `--build_ribbon_demo=y` 单独启用，构建目标为 `pano-ribbon-demo`。
它与正式程序共用上面的 SARibbon 静态安装。独立运行和验证操作见 [Ribbon Demo](demo/ribbon/README.md)。
三个 Demo 选项可以独立关闭。探针名称仅在 `--build_tests=y` 时出现。

## 运行

```bash
./build/linux/x86_64/debug/pano-reader
./build/linux/x86_64/debug/pano-reader /path/to/library
```

Windows 上可从仓库根目录运行 `xmake run pano-reader`，由 xmake 加载已配置的 Qt SDK。

首次启动进入欢迎页，可新建书库或打开已有书库。成功打开的书库会出现在“我的书库”及
“文件”和“书库”页的“打开书库”下拉菜单。可以设为默认、修改本机显示名称、重新定位或
从列表移除。移除入口只清理本机条目和标签记录。也可以直接把 PDF 拖到窗口或书库页导入。

在“设置 → 数据与存储”中选择启动时打开上次书库、指定默认书库或显示书库选择页。恢复
阅读标签可独立开关，各书库分别记住标签顺序和活动书籍。命令行传入的目录优先。启动目标
离线时可从选择页重新定位，重新定位会核对已登记的书库身份。

“笔记 → 阅读报告”可查看整书、当前分组或当前笔记的连续报告。“导出阅读报告”生成含
资源的 ZIP。独立笔记、按分组组织的 Markdown 目录和结构化 JSON 使用各自的导出命令。

示例 PDF：`examples/sample-paper.pdf`（源文件 `examples/sample-paper.tex`）。

## 数据交换、备份与迁移

- 在“书库 → 数据交换”中导出选中书籍或导入 `.panobook`。完整包包括已校验的 PDF；
  轻量包保留书籍信息、标注、笔记、书签和资源，可在导入后重新定位 PDF。
- 在“备份与迁移”中备份整库为 `.panolib`。恢复始终发布到新的目录。迁移同一个书库时
  保留身份，长期同时使用两个目录时选择独立书库。完整恢复生成内部 PDF，轻量恢复需在
  新设备匹配原文。备份包含回收站和已验证的协议原始副本。
- 在“数据维护”中检查整个书库或所选书籍，查看异常位置和存储统计。完整检查会读取源 PDF
  和正式资源，可取消。原文校验通过而阅读数据异常时，阅读器保留原文阅读并保护异常原件。
- 在“文件”页直接选择“导入配置”或“导出配置”。`.panoconfig` 可按类别交换外观、行为和
  工具预设。常用书库、默认入口、路径、标签和正式书库数据都保存在各自原有的位置。
- 跨设备顺序使用书库。关闭原设备上的会话并完成文件复制后再打开新目录。归档会拒绝
  不可移植的路径或不安全成员。两种归档及软件偏好的字段见 [数据交换格式](docs/specification/data-exchange-formats.md)。

## 书库目录

```text
<library>/
  library.json
  books/<book>/
    document.json
    annotations.json
    bookmarks.json
    source.pdf       # 仅拷贝模式
    cover.png
    assets/
  shelves/shelves.json
  state/reading.json
  state/history.json
  .pending-delete/    # 永久删除隔离与恢复标记
  .pano.lock
```

本机配置（主题、上次书库、打开标签、映射源覆盖）放在 Qt 配置目录，不写入书库。
完整字段与语义见 [`docs/specification/phase1-data-formats.md`](docs/specification/phase1-data-formats.md)。
`annotations.json` 使用 `schema_version: 4` 写入，保存 `annotations`、`notes` 和
`note_tree`。schema 3 在浏览和无修改保存时保持原样。首次需要升级时，由显式保存确认，
并在书籍目录保留 `annotations.json.schema3-*.bak`。schema 1/2 与未知版本会拒绝读取。

书籍的 `document.json` 新导入使用 schema 2。schema 1 可继续读取，首次需要修改清单时
须确认升级，并在同一书籍目录保留 `document.json.schema1-*.bak`。升级后使用支持 schema 2
的 PANO 版本管理该书库。封面保存在书籍目录的 `cover.png`。

在书库 Ribbon 的“源文件管理”中可检查 SHA-256、重新定位和转换存储模式。重定位支持
逐本选文件、批量替换根目录或在指定目录内扫描。正式应用前确认匹配结果，多候选时手动
选择。拷贝模式允许补回缺失且内容一致的内部 PDF。转换为映射模式时默认保留内部副本，
需要清理时请在转换对话框勾选。源文件快照的“已验证”状态仅用于当前运行，文件路径或
属性变化后需要重新确认。

原则：

- 源 PDF 只读；标注和笔记永远在书库目录中。
- 拷贝模式把 PDF 副本放进书库；映射模式只保存引用，可用本机 `sources.json` 重定位。
- 源文件哈希不一致、书库锁冲突、外部 JSON 修改都会拒绝写入并提示，不静默覆盖。
- 旧 Demo 的 `.pano` 数据不会自动迁移。

## 构建检查与探针

```bash
xmake -j4                                  # 全部目标
# 先使用 --build_tests=y 配置并构建
./build/linux/x86_64/debug/pano-library-probe
./build/linux/x86_64/debug/pano-exchange-probe
./build/linux/x86_64/debug/pano-phase1-probe examples/sample-paper.pdf build/probe/phase1-ui.png
./build/linux/x86_64/debug/pano-coordinate-probe
./build/linux/x86_64/debug/pano-text-geometry-probe
./build/linux/x86_64/debug/pano-interaction-probe
./build/linux/x86_64/debug/pano-phase2-probe
./build/linux/x86_64/debug/pano-note-probe examples/sample-paper.pdf
./build/linux/x86_64/debug/pano-report-probe
./build/linux/x86_64/debug/pano-open-timing "/path/to/book.pdf"
./build/linux/x86_64/debug/pano-pdf-timing examples/sample-paper.pdf
PANO_CONFIG_DIR=/tmp/pano-config QT_QPA_PLATFORM=offscreen \
  ./build/linux/x86_64/debug/pano-theme-probe
```

探针覆盖数据安全、导入与哈希、书架不变量、标注/笔记持久化、外部修改保护、阅读状态、
四种旋转与滚动坐标变换、文字选区合并、智能选择与浮动操作、主题与设置取消、四种页面
布局、缩放模式、搜索/书签/导航、复制粘贴、橡皮连续擦除、滚轮翻页冷却、Shift 两点路径、
Ribbon 属性组布局、缩略图缓存与全屏退出；报告探针覆盖深层标题、来源页、报告归属标记、
旧报告拒绝和 ZIP 不覆盖；Phase 2 探针还覆盖波浪线/折线/箭头与格式面板截图。
桌面效果由人工验收。数据交换与备份的验证记录见 [Phase 4.1.2](docs/development/log/phase4.1.2-results.md)。书库改造记录见 [Phase 4.1.1](docs/development/log/phase4.1.1-results.md)。正式 Ribbon 的记录见 [Phase 4.0.3.2](docs/development/log/phase4.0.3.2-results.md)
、[Phase 4.0.3.2.1](docs/development/log/phase4.0.3.2.1-results.md) 和 [Phase 4.0.3.3](docs/development/log/phase4.0.3.3-results.md)。Phase 4.0.2 见
[`phase4.0.2-results.md`](docs/development/log/phase4.0.2-results.md)，Phase 4.0.1.1 见
[`phase4.0.1.1-results.md`](docs/development/log/phase4.0.1.1-results.md)，Phase 4.0.1 见
[`phase4.0.1-results.md`](docs/development/log/phase4.0.1-results.md)，Phase 3.3.1 见
[`phase3.3.1-results.md`](docs/development/log/phase3.3.1-results.md)，Phase 3.3 见
[`phase3.3-results.md`](docs/development/log/phase3.3-results.md)，Phase 3.2.1 见
[`phase3.2.1-results.md`](docs/development/log/phase3.2.1-results.md)，Phase 3.2 见
[`phase3.2-results.md`](docs/development/log/phase3.2-results.md)，Phase 3.1 见
[`phase3.1-results.md`](docs/development/log/phase3.1-results.md)，Phase 2.2 见
[`phase2.2-results.md`](docs/development/log/phase2.2-results.md)，Phase 2.1 见
[`phase2.1-results.md`](docs/development/log/phase2.1-results.md)，Phase 2
见 [`phase2-results.md`](docs/development/log/phase2-results.md)，Phase 1.2 见
[`phase1.2-results.md`](docs/development/log/phase1.2-results.md)。

## 目录

| 路径 | 内容 |
| --- | --- |
| `src/app/` | `MainWindow`、`LibraryView`、`ReaderWorkspace`、`NoteEditDialog`、图标与界面组件 |
| `src/library/` | 书库、书籍、书架、导入与源文件解析 |
| `src/document/` | 书籍文档会话、笔记/标注事务、自动保存、阅读状态、书签 |
| `src/pdf/` | Qt PDF 文档封装与异步页面渲染缓存 |
| `src/reader/` | 分页布局与 PDF 视图 |
| `src/annotation/` | 标注数据、模型、命令、绘制与命中 |
| `src/note/` | 独立笔记模型、笔记树、Markdown/公式渲染、报告生成与 ZIP 导出 |
| `third_party/miniz/` | 固定版本 miniz 3.1.0（ZIP 写入，MIT） |
| `src/storage/` | JSON 原子写入、书库存储 |
| `src/settings/` | 本机配置、主题、设置窗口 |
| `docs/specification/` | 数据格式规范 |
| `docs/development/` | 阶段需求、结果记录、截图 |
| `demo/` | Phase 0、Markdown 和 Ribbon Demo，由根工程按选项包含 |
| `tests/` | 九项确定性功能探针（`--build_tests=y`） |
| `tools/` | 打开/渲染性能诊断（`--build_tools=y`）与示例 PDF 构建脚本 |
| `src/buildcfg/` | 按模块拆分的 xmake 目标定义 |

## 已知限制

- Windows x64 Release 已通过 MSVC 构建和离屏启动检查。Windows 桌面交互与高 DPI 仍待验收。
- 搜索只针对 PDF 文本层；扫描 PDF 无可搜索文本。文字选择限制在单页；不支持 OCR 或
  PDF 导出；双栏论文跨栏选区仍建议人工复核。
- 从书库打开 PDF 时，加载标签在后台校验完整 SHA-256，主线程随后建立阅读会话。文件设备跨线程
  移交失败时回退到同步校验。现有测量使用 Linux 离屏环境与合成 PDF，真实复杂文档的首屏耗时
  仍待验证。详见[阅读器性能记录](docs/development/log/phase4.2.2.2-results.md)。
- Ribbon 在各主题、窄窗口与高 DPI 下的桌面呈现待人工验收。
- 多文档切换、缩略图快速切换、真实拖拽手势和大书库回归仍需人工验收。
- 本阶段不包含云同步、账号、移动端或多人协作。

## 许可

MIT，见 [`LICENSE`](LICENSE)。
