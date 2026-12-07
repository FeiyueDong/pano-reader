# PANO 项目约定

本文件面向在本仓库工作的编码代理与贡献者。它补充 `README.md`，不替代产品文档。

## 构建、运行与视觉检查

构建可在本机执行。运行、截图和桌面检查的范围以当前阶段文档及用户授权为准。

```bash
# 默认：正式程序及内部静态库，不包含测试、诊断或 Demo
xmake f -c -m debug --qt=/home/yue/Qt/6.12.0/gcc_64 \
  --build_tests=n --build_tools=n --build_demo=n --build_markdown_demo=n --build_ribbon_demo=n
xmake -j4

# 功能探针 / 性能诊断
xmake f -c -m debug --qt=/home/yue/Qt/6.12.0/gcc_64 --build_tests=y
xmake -j4
xmake f -m debug --build_tools=y
```

Demo 默认关闭，由三个独立根选项按需包含：

- `--build_demo=y` 启用 Phase 0 PDF Demo，目标以 `pano-demo-` 开头。
- `--build_markdown_demo=y` 启用 Phase 3.0 Markdown Demo，目标为 `pano-markdown-demo`。
- `--build_ribbon_demo=y` 启用 Phase 4.0.3.1 Ribbon Demo，目标为 `pano-ribbon-demo`。
  在 [`demo/ribbon/README.md`](demo/ribbon/README.md) 中按当前 Qt SDK 与工具链准备静态依赖。

局部 `demo/*/xmake.lua` 不是独立构建入口；修改 xmake 组织前后先用
`xmake f -c` 清理配置，必要时删除 `build/.deps`、`build/.gens`、`build/.objs`、
`build/.build_cache`，避免旧 target 缓存残留。

- 更改 Qt/C++ 代码后至少运行一次 `xmake -j4`；探针位于 `tests/`，需要
  `--build_tests=y`；涉及数据层时运行 `pano-library-probe`；涉及阅读器坐标时运行
  `pano-coordinate-probe`；涉及文字选区合并时运行 `pano-text-geometry-probe`；
  涉及主界面/会话时运行 `pano-phase1-probe`。性能诊断位于 `tools/`，需要
  `--build_tools=y`。
- 视觉检查使用真实运行或离屏探针生成的截图；不要把“编译通过”当作视觉验收。
- 探针是稀疏检查，不替代人工 GUI 测试。添加探针时优先覆盖数据安全、格式契约、
  坐标变换和持久化闭环，避免为每个控件写脆弱的 UI 测试。
- `demo/` 内的目标由根工程按选项包含，正式目标不链接 Demo 源码。Phase 3.2 起 MD4C/JKQT 是正式笔记模块的正常依赖；关闭 Markdown Demo
  只排除 Demo 自身目标，不排除正式渲染模块。
- 正式应用与独立 Ribbon Demo 共用 SARibbon v2.9.8 静态安装，由 `src/buildcfg/saribbon.lua` 管理。
  先按 README 使用同一 Qt SDK、架构和模式准备依赖。一般 xmake 构建只使用本地库。
- Ribbon Demo 使用内存中的模拟工作区和独立应用命名空间。验证以 Demo 实际交互和构建隔离为主，
  单独修改该 Demo 时无需运行正式功能探针。

## 数据安全（最高优先级）

- 源 PDF 始终只读；不修改、不覆盖、不把标注写回 PDF。
- 用户书库是真实数据：测试使用 `/tmp` 或 `build/probe/` 下的临时书库，不在仓库内
  或用户书库中写入测试数据。Phase 3.1 起新版笔记协议不兼容旧数据，禁止直接在
  `~/Documents/pano` 写入新格式；使用临时书库或经确认的新测试书库。
- 不自动迁移或重写旧 Demo `.pano` 数据；不静默修复格式错误。
- 写入 JSON 使用 `QSaveFile`；书库索引写入必须经过外部修改检查。
- 遇到哈希不一致、锁冲突、未知 `schema_version`、缺失清单时拒绝并提示，不能猜测。
- 删除书籍、带笔记的标注必须有明确确认；撤销必须恢复完整对象和笔记。

## 数据契约

- 持久化格式以 `docs/specification/phase1-data-formats.md` 为准。修改字段时同时更新
  实现、规范文档和探针。
- 标注坐标是未旋转页面 pt 坐标，左上原点；页面索引 0-based。不要把 viewport 坐标、
  旋转后坐标或 DPR 写入文件。
- 阅读/标注/书籍数据放在书库；主题、字体、窗口与源路径覆盖放在本机配置。

## 代码与提交

- C++20，命名空间 `pano`；Qt 6 Widgets + Qt PDF；不引入 WebEngine 或网络依赖。
- 保持模块边界：`app/` 界面，`library/` 书库，`document/` 会话，`pdf/` 渲染，
  `reader/` 视图，`annotation/` 标注，`note/` 笔记，`storage/` 持久化，`settings/` 配置。
- 修复问题优先定位根因，不用统一偏移、全局缩放或数据重写掩盖坐标错误。
- 不提交 `build/`、临时书库、截图缓存或个人路径。
- 文档使用中文；代码标识符和 JSON 字段使用英文。


## Phase 3 探针（历史范围）

- `pano-note-probe` 覆盖笔记 schema 3、一对一关联、笔记树、跨模型撤销、旧 schema
  拒绝、编辑器目标绑定，以及正式 MD4C + JKQTMathText 的矩阵/分段公式渲染。

## Phase 2 探针

- `pano-phase2-probe` 覆盖四种页面布局、缩放模式、复制粘贴、书签、搜索、全屏、连续
  橡皮、滚轮翻页冷却、Shift 两点路径和属性栏高度；涉及 `bookmarks.json`、
  `reading.json` 布局字段或阅读器交互时必须运行。
- 缩略图/全屏/查找相关改动还应目视检查 `build/probe/phase2-layout.png`、
  `phase2-thumbnails.png`、`phase2-search.png`、`phase2-fullscreen.png`。
- `pano-pdf-timing` 用于大 PDF 打开/首屏测量，例如
  `./build/linux/x86_64/debug/pano-pdf-timing "/path/to/book.pdf"`。

## Phase 3.1 笔记模型（历史契约）

- `annotations.json` 为 `schema_version: 3`，同时保存 `annotations`、`notes`、`note_tree`。
  旧 schema 1/2 必须拒绝读取并保持文件不变，不做自动迁移。
- 涉及笔记模型、笔记树、关联、撤销或书库统计时运行 `pano-note-probe`；涉及阅读器/标注
  回归时同时运行 Phase 1/2 探针。
- 新版笔记协议不兼容 `~/Documents/pano` 中已有旧数据；不要直接向用户书库写入新格式。
  测试使用临时书库或经确认的新测试书库，旧格式拒绝测试使用临时副本。

## Phase 3.2.1 笔记数据安全

- 编辑器草稿不属于正式数据。自动保存、主窗口保存、切换标签/书籍不得隐式提交草稿；
  只有 `NoteEditDialog` 的显式保存，或关闭/退出时明确选择“保存”，才调用
  `DocumentSession::commitNoteDraft()`。
- 笔记保存先写 `annotations.json`，成功后才发布 Note/NoteTree/NotePoint 模型并入撤销栈；
  写入失败或外部文件指纹变化时保留草稿，不得先改内存再补写。
- 取消新建定位笔记不得留下 NotePoint、Note、树节点或 undo 项。草稿插入但未提交的
  `assets/` 文件按 `NoteEditDialog` 的 `m_draftAssets` 清理，已保存附件不得误删。
- 导出与 Markdown 资源路径必须拒绝越界、绝对路径、UNC/盘符、符号链接和覆盖已有目标；
  导入图片限制大小与像素数。
- `src/buildcfg/*.lua` 是模块目标定义，根 `src/xmake.lua` 只负责包含；新增库或源文件时同步
  更新对应模块。

## Phase 3.3 阅读报告与 ZIP

- `src/note/NoteDocumentBuilder` 只接收稳定的 Note/NoteTree 快照，按正式 `childIds()`
  顺序生成 Markdown；UI 排序/过滤不得影响报告顺序，报告不得写回笔记。
- 整书报告发布到 `<book>/export/report/`；分组/单篇使用 `export/` 下的临时目录并在
  窗口关闭/刷新时清理。发布必须是唯一临时目录内的校验后原子切换，失败保留旧报告。
- ZIP 使用仓库内固定版本 `third_party/miniz`（MIT），不调用外部 `zip`，不写绝对路径、
  `..`、符号链接或重复条目；包内只有一个安全顶层目录。
- 报告资源只能来自书库 `assets/`，按实际 Markdown 引用复制；不得把数学图片当附件，
  不得回退到原始资源目录。
- 编辑草稿不属于正式数据；报告生成只读取已提交模型。`pano-note-probe` 和
  `pano-report-probe` 覆盖报告、资源、ZIP 与原子发布；涉及笔记/报告时同时运行。
- 正式依赖：系统 MD4C 0.6（Windows 用 `MD4C_ROOT`）、JKQTMathText、仓库内 miniz。
  不再通过 xmake 包管理器隐式下载 MD4C 或 ZIP 库。

## Phase 3.3.1 报告与摘录稳定化

- 文本/区域摘录必须先确认目标笔记，再写入草稿 Markdown 和 `assets/`；取消目标切换
  不得改变旧草稿，也不得留下标注、笔记或树节点。
- 编辑器打开已有笔记时先完成目标切换，再按稳定 ID 查询并复制 Note；保存后以已提交
  Note 为基线，禁止跨保存保留旧指针。
- 报告页码映射使用 0-based，只在输出 `*原文：第 N 页*` 时加一；摘录来源页用实际文本/
  区域选择页，不用当前页替代。
- 阅读窗口切换范围、刷新报告都采用候选快照；失败时保留旧文档/旧资源。ZIP、目录和
  JSON 导出不得静默覆盖。
- 报告目录必须带内部 `.pano-report` 归属标记；未标记旧目录不得自动覆盖或删除。

## Phase 4.0.1 阅读工具（历史契约）

- `annotations.json` 只读写 schema 3；schema 1/2 或未知版本拒绝读取，不自动迁移、
  不降级、不重写未修改的旧文件。
- 箭头端点使用 `start_ending` / `end_ending`（`none/open_arrow/closed_arrow`），
  不复制第二份几何；折线/多边形复用 `path`。
- 格式面板只修改当前选中标注，不写工具预设；工具快捷颜色按工具保存在 `tools.json`。
- `pano-phase2-probe` 覆盖多顶点绘制的中间状态、箭头端点即时更新和格式面板截图；
  `pano-note-probe` 覆盖 schema 3 读写及旧协议拒绝。涉及标注几何/类型/样式时同时运行两者。

## Phase 4.0.1.1 标注工具稳定化（历史契约）

- 折线/多边形草稿只在双击、Enter、数字键盘 Enter 时提交；Backspace 撤销最后顶点，
  Esc/工具切换/旋转/关闭取消。释放鼠标不得清空草稿，所有顶点限定同一页。
- 新建、顶点拖动和 JSON 读取共用 `Annotation::isValidPathGeometry()`：折线至少
  2 点、多边形至少 3 点、拒绝非有限/相邻重复点/近零面积多边形。
- 格式面板按标注类型显示属性，只提交可见字段；修改端点、颜色等字段时保留未显示
  字段的精确值，描边和填充不得同时关闭。面板修改不写工具预设。
- 快捷颜色编辑按槽位编号进行，允许槽位颜色重复；仍按工具分别保存。
- `annotations.json` 只接受 schema 3；旧 schema 1/2 拒绝读取且文件不变。

## Phase 4.0.2 界面与阅读体验（Ribbon 迁移前）

- 主题颜色统一由 `ThemeManager::ThemeColors`/`styleSheet()` 生成，不在窗口代码里散落
  写死浅色或深色值；主题切换不得改变阅读位置、标注、草稿、搜索或撤销栈。
- 阅读器标注工具按文本/线/形状/画笔分组；组按钮左键使用上次成员，箭头菜单切换成员，
  上次成员存本机 `QSettings`，不进入书库数据。
- 快捷颜色按工具分别保存，槽位 1–7 允许重复颜色；快捷颜色只修改当前工具样式，不写
  选中标注。选中对象的属性只在右侧“格式”面板修改。
- `pano-phase2-probe` 额外覆盖分组按钮成员数量、菜单切换与“左键记住上次工具”；涉及
  阅读器工具栏或主题时同时运行主题探针。

## Phase 4.0.3.2 正式 Ribbon

- 主窗口拥有一套 Ribbon 和共享状态栏。阅读工作区保留画布、侧栏和临时交互。
- 依赖活动文档的命令统一绑定当前工作区。切换文档时处理待保存的工具预设和临时绘图，
  保留文档工具和笔记编辑草稿。折叠属于 `workspace.json` 本机设置。
- Ribbon 的快捷颜色和样式只改工具预设，右侧格式面板只改对象。单双页与连续阅读
  使用既有布局接口。改动场景联动、工具、状态栏或全屏时运行 Phase 1/2 和主题探针；
  涉及笔记入口时同时运行笔记和报告探针。
- 本阶段的独立运行、桌面视觉和交互验收由用户完成；保留已有探针的离屏截图行为。


## Phase 4.0.3.3 标注模型与资源

- 现行 `annotations.json` 读取合法 schema 3 和 4，写入 schema 4。首次升级已有书籍须由
  首次实际编辑确认，保留并验证原始备份。浏览、无修改保存、自动保存和切换标签不升级数据。
  schema 1、2、未知版本及 schema 3 中的内容标注拒绝读取。
- 文本框、图片、链接使用页内矩形及独立 `content`。图片资源路径必须规范化并留在本书
  `assets/`。保留撤销/重做及笔记引用的资源。跨书粘贴图片时重新导入数据。
- 区域高亮工具以矩形保存，框选继续是临时选区。截图按页面坐标合成，编辑器截图按
  会话和笔记 ID 绑定，保留草稿显式保存规则。
- 涉及内容、协议或资源时运行 `pano-note-probe`，并按受影响范围运行
  library、coordinate、phase1、phase2、interaction、report 和 theme 探针。

## Phase 4.1.1 书库管理与数据组织

- 新书的 `document.json` 使用 schema 2。schema 1 可读，首次正式修改须确认升级，保留
  经指纹验证的 `document.json.schema1-<UUID>.bak`。书名变更保留书籍 ID 和目录。写入前
  检查书库锁、索引、清单 ID 和指纹。未知版本、错误格式及外部变化拒绝覆盖。
- 标签按 Unicode 大小写折叠去重，保留首个显示名称。阅读状态由用户显式修改。
  正式封面使用同目录 `cover.png`，图片限大小及像素数，原子写入失败保留现有封面。
- 列表只做源文件的轻量状态检查。验证或绑定使用 SHA-256。映射重定位写入本机
  `sources.json`，拷贝恢复只能补回缺失的合法内部 PDF。转换前处理活动阅读会话和未保存
  草稿。转为拷贝先发布已验证副本再提交清单。转为映射使用书库管理范围之外的已存在
  PDF，提交前处理本机覆盖。内部副本默认保留，经确认且外部绑定验证后才清理。
- 批量命令使用当前可见选区的稳定书籍 ID。耗时读取可在任务线程执行，由主线程串行
  发布正式数据。书库锁、外部索引修改等系统级错误中止批次，局部错误按书籍记录。
- 使用临时书库与独立 `PANO_CONFIG_DIR`。书库数据和界面联动复用 `pano-library-probe`
  和 `pano-phase1-probe`，相关阅读与笔记改动按影响范围运行现有探针。Phase 4.1.1 的
  真实桌面、视觉和交互验收由用户完成，保留已有探针的离屏截图行为。

## Phase 4.1.2 数据容错与保护

- 清单身份、协议和源绑定严格校验。可选元信息允许缺省，异常值只在界面回退，正式写入只改
  用户实际修改的字段。书架、阅读位置、历史和本机覆盖异常时暂停该文件的写入。
- 正式阅读数据异常时，合法且哈希一致的原文仍可进入保护模式。禁止把空标注、空笔记树
  或部分模型写回原件。首次实际编辑 schema 3 前确认、核验备份并建立 schema 4 基线，
  或随显式笔记提交一起原子升级。拒绝/失败不得发布本次编辑及撤销项。

- 数据归档使用固定版本 miniz 的 ZIP64 流式接口。成员经路径、冲突、类型、尺寸、CRC 和
  SHA-256 校验。使用同一目标文件系统内的私有目录或临时文件，验证完成后无覆盖发布。
- 归档快照开始前刷新正式待保存数据，隔离仅属于编辑草稿的资源。锁定正式写入，结束时
  解锁。完整归档重新校验 PDF，轻量省略原文。诊断或归档不得清理未引用的正式资源。
- 书库恢复仅使用新目录。拷贝缺源可补回合法内部文件，schema 3 映射待定位使用
  `source.path: null` 并忽略本机覆盖，绑定必须重新核验原哈希。允许迁移保留身份或
  独立使用新 Library ID，保留 Book ID。
- 复用 `pano-exchange-probe` 覆盖归档往返、身份、路径与取消。所有检查使用临时书库和
  独立本机配置。真实桌面、Windows/MSVC 和不同 DPI 由用户验收。

## Phase 4.1.2.1 数据管理收尾

- 单书包对无法安全提取的阅读位置与历史发出警告并等待确认。整库备份可确认保留
  书架文件缺失，恢复时继续保护书架写入。归档 schema 保持 1。
- 导入恢复只处理索引、目录和清单身份可核实的已发布书籍，保留较新的辅助数据和
  冲突记录。显式结束待处理事项时将原记录移入书库内的非活动事务历史目录。
- 路径提示异常只影响定位提示。书名与新建目录分开，目录遵循跨平台归档路径约束。

## Phase 4.3.1 界面与本机书库工作区

- 默认书库、上次成功入口与当前打开书库分别追踪。本机 `workspace.json` schema 2 按
  `entry_id` 保存标签和活动书籍；同一 Library ID 的不同目录不能合并。旧 schema 1 首次
  写入升级前备份并校验原件，未知版本与外部修改保护写入。`.panoconfig` 保持 schema 1。
- 切换前预检目标并安全保存旧会话。同一时间只持有一个正式书库写锁，异步打开结果按
  书库代次检验；工作区入口和标签只在正式打开及成功建立阅读会话后更新。
- Ribbon 外观初始化先应用基础字体和主题，缓存失效使用 SARibbon v2.9.8 公开接口。
  保持分类设置通知及延迟辅助面板。整书报告无须初始化笔记树；报告窗口和 Ribbon ZIP
  导出共用已提交数据和无覆盖校验。
- 复用现有探针检查配置迁移、跨书库状态及报告输出。保留既有离屏探针输出，实际桌面、
  DPI 及跨屏 Ribbon 视觉验收由用户完成。
