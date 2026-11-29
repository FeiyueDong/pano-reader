# PANO Phase 3.3 结果记录：笔记阅读与报告导出

## 1. 基线与范围

- 需求文档：`docs/development/11.PANO_Phase3_3_Note_Review_and_Report_Export.md`
- 文档记录的基线：`1472cc2`（包含 Windows 构建修复）
- 本轮实际起点：`74a1890 fix: stabilize note drafts and resources`
  - 当前检出没有 `1472cc2` 这个提交；其 Windows 构建修复内容按文档要求在本轮
    构建配置中重新落实，但不宣称已在该提交上验证。
- 本轮只修改正式 `src/`、`tests/`、`resources/`、`docs/` 和 `xmake.lua`；未修改
  `demo/` 归档源码。

## 2. 完成内容

### R01 构建与依赖

- `src/xmake.lua` 只包含 `src/buildcfg/*.lua`；正式目标、测试和 Demo 的选项边界保持
  不变。
- MD4C 0.6 改为系统依赖：Linux 由发行版提供头文件和库；Windows 通过
  `MD4C_ROOT` 指向自行准备的 0.6 前缀。移除了会触发 xmake 包管理器隐式下载的
  `add_requires("md4c")`，避免构建时访问网络或依赖只读全局缓存。
- JKQTMathText/JKQTCommon 仍通过 `JKQT_ROOT` 或默认 `build/deps/jkqt/usr` 选择；
  `JKQT_MATHTEXT_LIB`、`JKQT_COMMON_LIB` 可覆盖库名。
- ZIP 不再依赖 libzip 或外部 `zip`：仓库内固定 miniz 3.1.0（MIT），只编译 C 源文件，
  并在 `pano-note` 中链接。新增 `third_party/miniz/LICENSE` 和说明。
- Linux 配置与构建已验证；Windows/MSVC 构建未在本环境验证。

### R02 编辑器字段基线与冲突

- `NoteDraft` 增加 `hasBaseline`、`baselineTitle`、`baselineMarkdown`。
- `DocumentSession::commitNoteDraft()` 按字段三方比较：草稿未修改的字段采用当前正式值；
  草稿与正式值相对基线都变化且不同，拒绝覆盖并保留草稿：
  - `标题已在其他位置被修改。请先处理冲突，当前草稿未覆盖新标题。`
  - `正文已在其他位置被修改。请先处理冲突，当前草稿未覆盖新正文。`
- 保存后刷新编辑器基线；新笔记/笔记点仍走先写文件、后发布模型和撤销栈的顺序。
- `openNewNote` / `openExistingNote` 返回成功状态；`openNewNoteAtPoint` 只有在目标
  切换真正成功后才记录待创建点，避免取消切换后误留定位笔记状态。

### N01 报告生成

- 新增 `src/note/NoteDocumentBuilder.{h,cpp}`，不依赖 QWidget、PdfView、ReaderWorkspace
  或 DocumentSession。
- 支持整书、分组、单篇范围；DFS 按 `NoteTree::childIds()` 正式顺序，不受 UI 排序/过滤
  影响。
- 书为一级标题，根分组为二级，子层级递增；正文 ATX/Setext 标题按笔记标题层级偏移，
  超过六级时转成 `- **标题**` 并保持后续内容合法缩进。
- 跳过没有笔记的分组；用户明确选择空分组时保留标题和 `*（暂无笔记）*`。
- 关联笔记写 `*原文：第 N 页*`（1-based），独立笔记不写伪造页。
- 代码围栏、行内代码、数学块、引用、列表中的 `#` 不会被误当作标题；未闭合围栏会
  安全补齐并给出 warning。
- 生成的稳定锚点使用 `pano-<node-id>`；Markdown 渲染器只保护这类生成锚点，用户 HTML
  仍被 `MD_FLAG_NOHTML` 转义。

### N02 报告发布

- 整书报告：`<book>/export/report/report.md` 与 `report.md/assets/`。
- 分组/单篇报告使用 `<book>/export/` 下唯一临时目录，窗口关闭或刷新时清理。
- `NoteDocumentExporter::publishReport()` 先建立唯一临时目录、复制并校验实际引用资源，
  成功后再替换旧报告；失败保留旧报告。
- 发布只复制 Markdown 中实际引用的 `assets/` 图片；数学图片是文档资源，不写入
  `report.md/assets/`。
- 不递归删除未知目录；临时/旧目录必须通过 PANO 命名与边界校验。

### U01/U02 阅读窗口

- 新增非模态 `src/app/NoteReviewWindow.{h,cpp}`：
  - 只读 `MarkdownPreview`，独立窗口；
  - 工具栏：目录开关、查找、上一处/下一处、字号缩小/放大、刷新、导出 ZIP；
  - 目录使用生成锚点，点击跳转；默认隐藏；
  - 状态栏显示范围、分组数、笔记数、过期状态和导出结果；
  - 正式笔记/树/关联变化时标记过期，不自动静默刷新；刷新失败保留旧内容并报错；
  - 导出前如过期则先刷新，刷新失败不导出旧内容。
- 右栏笔记页新增“阅读笔记 / 笔记总览”按钮和树右键入口；范围按当前选择：
  根 → 整书，分组 → 分组，笔记 → 单篇。普通双击笔记仍进入编辑。

### U03/S01 树与过滤

- 笔记过滤增加匹配计数“匹配 N 篇笔记”，过滤时展开匹配路径，清除过滤后恢复过滤前的
  展开状态；过滤/排序不改变正式树顺序和报告顺序。
- 虚拟书籍根仍不可重命名、移动、删除。

### X01/X02 ZIP 与资源

- 新增 `src/note/NoteDocumentExporter.{h,cpp}`。
- ZIP 使用 miniz 直接写入；包内单一顶层目录 `<名称>_阅读笔记/`，包含 `report.md` 和
  `assets/`。
- 条目拒绝绝对路径、盘符、UNC、`..`、符号链接、重复名称、超限包和已存在目标。
- 资源扫描跳过代码块/行内代码，支持行内和引用式图片，拒绝越界、符号链接、非普通
  文件、超过 32 MiB 单文件或 512 MiB 总量。
- ZIP 先写临时文件再重命名，失败删除临时文件。

### E01/E02 文本与区域摘录

- 文本选区浮动工具栏“摘录”菜单支持：摘录为新笔记、追加到当前笔记、追加到指定笔记。
  默认不创建 PDF 标注，使用引用块和来源页。
- 区域选区“摘录”菜单生成 `![原文截图](assets/capture-*.png)` 和来源页，不创建 PDF
  标注；区域图只包含页面渲染与既有标注，不含选择框/浮动工具栏。
- 摘录写入编辑器草稿，不自动保存；新建/追加目标切换失败时不写入。
- 草稿取消时由 `NoteEditDialog` 的草稿资源集合清理；已保存附件不误删。

## 3. 构建与验证

### 构建

```bash
xmake f -c -m debug --qt=/home/yue/Qt/6.12.0/gcc_64 \
  --build_tests=n --build_tools=n --build_demo=n --build_markdown_demo=n
xmake clean && xmake -j4
```

结果：`build ok, spent 15.296s`；`pano-reader --help` 退出码 0；离屏打开示例 PDF
`timeout 4` 退出 124（预期超时），只有 Qt 离屏 `propagateSizeHints` 警告，无崩溃。

### 功能探针

`--build_tests=y` 下九项探针全部通过：

```text
pano-library-probe          library probe passed
pano-coordinate-probe       coordinate probe passed: 4 rotations x 3 zooms x 5 points
pano-text-geometry-probe    text geometry probe passed
pano-phase1-probe           phase1 probe passed (0 failures)
pano-phase2-probe           phase2 probe passed (0 failures)
pano-interaction-probe      exit 0（生成文本/区域交互截图）
pano-note-probe             note probe passed (0 failures)
pano-theme-probe            theme probe passed (0 failures)
pano-report-probe           report probe passed
```

新增 `pano-report-probe` 覆盖：

- 整书标题/根分组/嵌套分组/笔记标题级别；
- 正文标题偏移、空分组跳过、空分组占位；
- 未闭合围栏 warning；分组/笔记计数和目录条目；
- 报告发布、资源复制、拒绝缺失资源、失败保留旧报告；
- ZIP 顶层目录、条目安全、报告+资源数量；
- 旧报告在发布失败后保持不变。

`pano-note-probe` 新增阅读窗口检查：

- 整书报告自动发布 `report.md`；
- 目录按钮存在并生成目录截图；
- 查找框存在并接受查询；
- 正式变化后标记过期，刷新后清除过期状态。

## 4. 视觉检查

- `docs/development/log/phase3.3-review.png`：1000×760 阅读窗口，标题层级、来源页、
  公式和状态栏可读；生成锚点不再显示为 `<a name=...>` 文本。
- `docs/development/log/phase3.3-review-toc.png`：目录展开，层级和选中项可见。
- 既有 `phase3.2.1-note-tree.png`、`phase3.2.1-note-editor.png` 仍作为笔记树/编辑器
  回归截图；本轮未重新做完整主题矩阵视觉验收。

## 5. V01–V34 状态

| 类别 | 状态 | 说明 |
| --- | --- | --- |
| V01–V05 构建/依赖 | 部分通过 | Linux 默认/测试构建通过；Windows/MSVC 未验证；MD4C 改为系统依赖，Windows 需 `MD4C_ROOT` |
| V06–V10 报告生成 | 通过（离屏/探针） | 层级、顺序、空分组、来源页、代码围栏、锚点、目录由探针和截图覆盖 |
| V11–V15 发布/失败恢复 | 部分通过 | 资源缺失、旧报告保留、ZIP 结构有探针；写失败/权限/磁盘满未实际注入 |
| V16–V20 阅读窗口 | 部分通过 | 自动生成、目录、查找、刷新、过期有离屏检查；真实窗口拖动/多显示器/高 DPI 未验证 |
| V21–V24 摘录 | 部分通过 | 菜单和草稿写入已实现；真实选区手势、取消清理、追加指定笔记的 GUI 流程未逐项人工验收 |
| V25–V28 树/过滤 | 部分通过 | 计数、展开恢复、正式顺序不变已实现；大数据量过滤性能未测 |
| V29–V32 资源/ZIP | 部分通过 | 路径、符号链接、缺失资源、ZIP 条目有探针；Windows 盘符/UNC、ZIP 解压兼容性未实测 |
| V33–V34 文档/回归 | 部分通过 | 文档更新；九项探针通过；未做完整人工 V01–V34 清单 |

## 6. 已知限制

- Windows/MSVC 未在本机验证；MD4C 需要用户提供 `MD4C_ROOT`。
- 报告发布失败时的磁盘满、权限拒绝、杀毒软件占用未注入测试。
- 报告章节编号选项存在，但默认关闭，未对所有层级做编号视觉验收。
- 阅读窗口字号调整保留的是粗略滚动位置；跨锚点的精确相对位置仍可能偏移。
- 摘录追加到指定笔记依赖编辑器当前草稿；目标笔记被外部删除/撤销时只在保存阶段报错。
- 未做完整 V01–V34 人工 GUI 验收；探针和截图不等同于人工验收。

## 7. 结论

Phase 3.3 的核心链路已可工作：正式模型生成连续报告、发布到书库派生目录、阅读窗口
支持目录/查找/字号/刷新/过期提示，并能导出带真实资源的 ZIP；文本和区域摘录不再
默认创建 PDF 标注。构建和九项探针通过，Linux 上可作为下一阶段基础。Windows、失败
注入和完整人工清单仍应继续验证，不能把本轮结果表述为 V01–V34 全部通过。
