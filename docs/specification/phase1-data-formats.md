# PANO Phase 1/2/3.1 数据格式规范

本规范描述 PANO 正式版书库、书籍、标注与本机配置的持久化格式。实现代码位于
`src/storage/`、`src/library/`、`src/settings/` 和 `src/annotation/`。

## 1. 通用约定

- 所有文本文件为 UTF-8 编码的 JSON，带缩进和末尾换行，便于人工检查与版本管理。
- 每个文件都有 `format` 字段标识用途，并有 `schema_version`。当前 `annotations.json`
  使用版本 `3`，其余书库文件使用版本 `1`；未知版本或未知 `format` 必须拒绝写入，
  不能猜测、迁移或静默转换。
- 写入使用 `QSaveFile` 的提交语义，避免半写入文件。书库级索引写入前还会检查文件是否
  在本次打开后被外部修改。
- 书库目录以 `.pano.lock` 做单实例保护；锁只保护写入，不改变 PDF 源文件。
- 对象 ID 为 UUID 字符串；时间戳为 UTC ISO 8601 字符串，例如
  `2026-11-27T08:30:00.000Z`。
- 书库内相对路径使用 `/`，禁止绝对路径、`..`、反斜杠和逃逸书库根目录的路径。
- 标注坐标是 Qt PDF 页面可见坐标（未旋转视图），单位 pt，原点在左上角，X 向右，
  Y 向下。`page_index` 从 0 开始。DPR 不进入数据文件。

## 2. 书库目录结构

```text
<library root>/
  library.json
  books/
    <book directory>/
      document.json
      annotations.json
      bookmarks.json        # Phase 2；首次添加书签时创建
      source.pdf            # 仅拷贝模式
      cover.png
      assets/               # 笔记图片、截图
  shelves/
    shelves.json
  state/
    reading.json
    history.json
  .pano.lock
  .pending-delete/          # Phase 2 永久删除隔离与恢复标记
```

书库根目录由用户选择；缓存和日志不得写入书库。本机配置位于 Qt 的配置目录
（`QStandardPaths::AppConfigLocation`），测试可通过 `PANO_CONFIG_DIR` 覆盖。

## 3. `library.json`

书库索引，只保存书籍的身份、目录与显示状态；标题、作者等元信息以
`document.json` 为准。

```json
{
  "format": "pano-library",
  "schema_version": 1,
  "id": "3a0b2c7e-9d55-4b5b-8a91-6a4f4b8a1c2d",
  "books": [
    {
      "id": "0e9b4d3a-6f6f-4c86-9d5c-1f0b2f46f1a1",
      "directory": "books/sample-paper-a1b2c3d4",
      "favorite": false,
      "deleted_at": null
    }
  ]
}
```

- `books[].directory` 必须位于 `books/` 下。
- `deleted_at` 为 `null` 表示未删除；字符串表示软删除时间。软删除不删除书籍目录、
  标注、笔记或拷贝的 PDF。
- 目录缺失只产生诊断信息，不自动删除索引条目。
- 永久删除仅接受回收站中的书；实现先把书籍目录移入书库根目录下的
  `.pending-delete/` 隔离区，并在其中写入操作标记。索引、书架、阅读状态与历史全部
  成功写入后才清理隔离目录；任一步失败会回滚。启动/打开书库时扫描 .pending-delete
  标记，按操作 ID 在当前书库的隔离区内定位目录。未提交且索引仍匹配的删除恢复原目录，
  已提交且索引不存在的删除清理隔离内容。无法校验或清理的记录保留并在诊断信息中提示。
  该目录存放内部恢复数据。

## 4. `document.json`

每本书的元信息与源文件绑定。

```json
{
  "format": "pano-document",
  "schema_version": 2,
  "id": "0e9b4d3a-6f6f-4c86-9d5c-1f0b2f46f1a1",
  "title": "PANO Phase 0 Sample Document",
  "author": "",
  "imported_at": "2026-11-27T08:20:00.000Z",
  "publication_year": null,
  "remark": "",
  "tags": ["论文"],
  "reading_status": "unread",
  "source": {
    "mode": "copy",
    "path": "source.pdf",
    "sha256": "905ce4da9f8e5c10bf64ed815b36cbca1c61cdaddd929395c058275b0093f899",
    "size_bytes": 126396
  }
}
```

- 编辑时 `title` 为非空白字符串，`author` 与 `remark` 为字符串。年份为 `null` 或 1000–9999 的整数。
  读取时身份、协议和源绑定严格校验。扩展元信息缺省或损坏时使用运行时默认值并报告异常字段。
  无标题时取目录名，无法解析的日期与年份按未知显示。修改时只写明确变更的字段，保留其他
  字段原值。
- 标签 trim 后忽略空项，按 Unicode 大小写折叠去重，保留首个名称。阅读状态由用户显式设置，
  值为 `unread`、`reading` 或 `finished`。
- schema 1 可读，新增字段的内存默认值依次为 `null`、空字符串、空数组和 `unread`。
  首次正式修改清单时须确认升级，原始字节保存在同目录 `document.json.schema1-<UUID>.bak`。
  修改以清单指纹检查和原子替换提交，拒绝无效格式、未知版本、外部变化及 ID 不匹配，保留未识别字段。
  升级后请使用支持 schema 2 的 PANO 版本管理书库。
- `cover.png` 为正式数据，可从 PDF 首页生成或从限大小、限像素数的本地图片解码并原子保存。
- `id` 与 `library.json` 中的书籍 ID 一致。
- `source.mode` 为 `copy` 或 `reference`。
- `copy` 的 `source.path` 是书籍目录内的相对路径（通常是 `source.pdf`）。
- `reference` 的 `source.path` 是绝对路径，作为可移植的默认值；本机重定位优先使用
  `sources.json` 中的覆盖路径。
- 轻量归档恢复的映射书籍使用 schema 3，`source.path` 可为 `null`。可选的绝对
  `source.path_hint` 仅用于定位提示，待定位书籍不读本机覆盖。正式绑定需核验 SHA-256，
  清除该书可能残留的覆盖并写入实际路径。无效提示只产生诊断，修改无关字段时保留原值。
  拷贝书籍可保留内部相对路径并等待补回文件。
  普通新导入继续使用 schema 2，schema 3 不降级。归档协议见
  [数据交换格式](data-exchange-formats.md)。
- `sha256` 为小写十六进制 SHA-256；导入、打开和更换源文件时必须校验。哈希不一致时
  必须拒绝并提示，不能静默绑定。
- `size_bytes` 为源 PDF 字节数。

映射重定位只更新本机覆盖文件，拷贝重定位只能补回缺失且哈希一致的内部 PDF。
转为拷贝时先校验并发布内部副本，再提交清单。原覆盖路径在拷贝模式下不参与解析。
转为映射时目标必须位于受书库管理的目录之外，先清除旧覆盖，再提交清单。
清单提交失败时恢复旧覆盖，原拷贝绑定仍有效。内部副本默认保留，明确选择清理时，
在映射绑定提交与验证后才考虑删除旧内部 PDF。外部 PDF 始终只读。

## 5. `shelves/shelves.json`

```json
{
  "format": "pano-bookshelves",
  "schema_version": 1,
  "shelves": [
    {
      "id": "c2a6d1b0-6f6a-4d3a-9f8e-2c3d4e5f6a7b",
      "name": "论文",
      "parent_id": null,
      "book_ids": ["0e9b4d3a-6f6f-4c86-9d5c-1f0b2f46f1a1"]
    }
  ]
}
```

- `parent_id` 为 `null` 表示顶层书架，否则必须是另一书架的 ID。
- 不允许自引用或循环；每本书可以属于多个书架。
- 删除书架只删除书架及其成员关系，不删除书籍文件或书籍索引；子书架上移到被删书架
  的父级。

## 6. `annotations.json`（schema 4）

Phase 3.1 起，标注与笔记分开存储：标注描述页面几何、样式及适用的独立内容，笔记是拥有稳定 ID 的独立
对象，可放在书库根或笔记树分组下，并可选地关联一个标注。一个标注最多关联一条笔记，
一条笔记最多关联一个标注。

```json
{
  "format": "pano-annotations",
  "schema_version": 4,
  "book_id": "0e9b4d3a-6f6f-4c86-9d5c-1f0b2f46f1a1",
  "annotations": [
    {
      "id": "d1f0d0a4-3a94-4d7a-9a1b-4f1b7f0f2b11",
      "page_index": 0,
      "type": "rectangle",
      "geometry": {"x": 80, "y": 120, "width": 300, "height": 90},
      "style": {
        "stroke_color": "#ccd94f4f",
        "stroke_width_pt": 2.0,
        "fill_color": null,
        "opacity": 0.8,
        "blend_mode": "normal"
      },
      "created_at": "2026-11-27T08:35:00.000Z",
      "modified_at": "2026-11-27T08:35:00.000Z",
      "z_order": 0
    }
  ],
  "notes": [
    {
      "id": "6b0ab10f-8525-4fc8-9eff-4f66d48b1ba2",
      "title": "阅读笔记",
      "markdown": "## 标题\n\n正文",
      "annotation_id": "d1f0d0a4-3a94-4d7a-9a1b-4f1b7f0f2b11",
      "created_at": "2026-11-27T08:36:00.000Z",
      "modified_at": "2026-11-27T08:36:00.000Z"
    }
  ],
  "note_tree": [
    {
      "type": "group",
      "id": "a3d7d1c9-6f2c-4f4c-8c31-f0f0a3e7a111",
      "title": "论文",
      "children": [
        {"type": "note", "note_id": "6b0ab10f-8525-4fc8-9eff-4f66d48b1ba2"}
      ]
    }
  ]
}
```

### 6.1 标注类型与几何

| `type` | 含义 | `geometry` 必填字段 |
| --- | --- | --- |
| `text_highlight` | 文本高亮 | `polygons`, `text_start`, `text_end`, `text` |
| `underline` | 文本下划线 | 同上 |
| `strikeout` | 文本删除线 | 同上 |
| `squiggly` | 文本波浪线 | 同上 |
| `line` | 直线或箭头 | `start`, `end` |
| `polyline` | 折线 | `points`（至少 2 个顶点） |
| `polygon` | 多边形 | `points`（至少 3 个顶点，闭合） |
| `rectangle` | 矩形 | `x`, `y`, `width`, `height` |
| `ellipse` | 椭圆 | `x`, `y`, `width`, `height` |
| `pencil` | 铅笔路径 | `points` |
| `highlighter` | 荧光笔路径 | `points` |
| `note_point` | 便签定位 | `point` |
| `text_box` | 文本框 | `x`, `y`, `width`, `height` |
| `image` | 图片 | 同文本框 |
| `link` | 链接 | 同文本框 |

折线和多边形的顶点必须为有限数，禁止相邻重复点；多边形至少 3 个非共线顶点
（面积不得接近零）。读取、新建草稿和顶点拖动使用同一校验，非法 JSON 整份拒绝。

- `polygons` 是文字选区的原始多边形数组，每个多边形至少 3 个点；每个文字选区保留
  PDF 文本索引 `text_start`/`text_end` 与摘录 `text`，用于重新打开后保持语义。
  写入时保留 PDF 引擎返回的原始选区多边形，不把合并后的显示几何写回文件；渲染、
  命中和定位时由 `TextSelectionGeometry` 在内存中按行合并，避免把词间距误判为永久
  几何。
- `points`、`polygons` 中每个点为 `[x, y]`。
- 不保存重复的 `rect`；矩形由几何字段推导，避免同一坐标出现两个权威来源。
- 兼容读取旧几何别名：`highlight`、`text_underline`、`text_strikeout`、
  `strike_out`、`excerpt`、`p1`/`p2`；正式写入只使用上表名称。
- 标注对象不再包含 `note` 字段；旧数据中的 `note` 不会被自动迁移。

三个内容标注均使用未旋转页面的 pt 坐标，矩形尺寸必须为正，几何必须落在有效页面。
独立内容写入 `content`，与原文选区的 `geometry.text` 分开。

| 类型 | `content` 字段 |
| --- | --- |
| `text_box` | `text` 为非空纯文本，最多 65536 字符 |
| `image` | `asset` 为书籍内规范化的 `assets/` 相对路径 |
| `link` | `target_type` 为 `url` 或 `file`，另有 `target` 和非空 `label`，分别最多 4096 和 512 字符 |

图片导入支持 PNG、JPEG、WebP、BMP，保存时转为 PNG，单文件最多 20 MiB，图像边长最多
8192 像素，总像素数最多 2400 万。图片路径拒绝绝对路径、UNC、盘符、反斜杠、`..`、
符号链接和书籍目录逃逸。合法引用缺失或损坏时保留标注并绘制占位。图片替换和删除保留
可供撤销、重做的原资源。书籍内复制可复用图片，跨书籍粘贴须重新导入图片数据。

网页目标使用含有效主机名的严格 HTTP/HTTPS URL，禁止用户信息。文件目标使用绝对路径，
Windows 路径保存为正斜杠形式。系统打开仅由明确交互触发。本地文件打开校验存在性、
普通文件、扩展名与内容类型，首版支持 PDF、纯文本、PNG、JPEG、WebP、BMP。

独立的剪贴板 MIME `application/x-pano-annotation+json` 继续读取旧形状的 schema 1。
内容标注使用 MIME schema 2，图片另带 `application/x-pano-annotation-image` 字节数据。
接收书籍导入经校验的图片字节，并重建该书籍的 `assets/` 引用。标准图片 MIME 可用于
创建图片标注。剪贴板与正式标注文件各自独立版本控制。

### 6.2 样式

- `stroke_color`：`#AARRGGBB`。
- `stroke_width_pt`：页面 pt，`0 < width <= 200`。
- `fill_color`：`#AARRGGBB` 或 `null`。
- `opacity`：`0..1`。
- 文本框和链接支持 `font_family`（空字符串使用默认字体）、`font_size_pt`（4..144 pt，
  默认 12）、`text_color`（`#AARRGGBB`）和 `text_alignment`（`left`、`center`、`right`）。
  图片仅应用整体 `opacity`。文本框超出边界的文字在显示时裁剪，完整正文仍保存在 `content`。
- `blend_mode`：`normal` 或 `multiply`。
- `line_style`：可选，`solid`（默认）、`dash`、`dot`、`dash_dot`、`dash_dot_dot`；
  旧文件缺省按 `solid` 读取。
- `stroke_enabled`：可选布尔值，默认 `true`；仅当为 `false` 时写入，表示不描边
  （填充仍可保留）。
- `start_ending` / `end_ending`：仅 `line`、`polyline` 可选，值为 `none`（默认）、
  `open_arrow`、`closed_arrow`；用于单向/双向箭头，不写重复几何。

`z_order` 为同页绘制顺序，数组顺序与创建顺序一致；缺少时按 0 读取。

### 6.3 笔记对象

- `id`：必填，UUID 字符串，全书库内稳定；编辑正文不改变 ID。
- `title`：必填显示标题；允许空正文，标题为空时实现层显示为 `未命名笔记`，写入时
  规范化为该默认标题。
- `markdown`：Markdown 正文，可为空字符串；相对图片路径仍相对于书籍目录下的
  `assets/`。
- `annotation_id`：`null` 或字符串。非空时必须指向同一本书内存在的标注 ID，并且该
  标注最多被一条笔记引用。
- `notes` 中每条笔记必须唯一；`note_tree` 必须引用存在的笔记且每条笔记恰好出现一次。
- 独立笔记不包含页面、坐标或样式副本；笔记与标注的关联只保存 `annotation_id`。

### 6.4 笔记树

- `note_tree` 是嵌套数组，顶层与每个 `children` 数组的顺序即同级显示顺序。
- 分组节点：`{"type":"group","id":"<UUID>","title":"<显示名>","children":[...]}`。
  分组不包含正文或标注关联，可嵌套；分组 ID 必须唯一，不允许循环。
- 笔记叶子：`{"type":"note","note_id":"<笔记 ID>"}`。叶子顺序决定同级顺序。
- 根节点不落盘；空 `note_tree` 表示没有分组或笔记。
- 实现限制：最大深度 32、最多 10000 个节点；超限拒绝写入。
- 删除分组时默认把直接子节点提升到父级并保留顺序；整棵子树删除需要显式确认。

### 6.5 写入与草稿语义

- `annotations.json` 是标注、笔记和笔记树的唯一提交点。编辑器草稿在用户显式保存前不属于
  正式数据，自动保存、主窗口保存或切换文档不得写入它。
- 一次笔记保存先在内存构造候选三集合，重新校验并检查文件指纹，再用 `QSaveFile` 写入；
  只有写入成功后才替换正式模型并进入撤销栈。写入失败或指纹不一致时不得先发布模型。
- 取消新建定位笔记不得留下 NotePoint、Note 或树节点；未提交的 `assets/` 文件由编辑器
  草稿生命周期清理，已提交笔记引用的附件不得删除。

### 6.6 校验与兼容

- 打开时校验 `format`、`schema_version` 为 3 或 4、`book_id`、标注 ID 唯一、笔记 ID 唯一、
  笔记关联目标存在且一对一、树引用存在且无重复/循环、每条笔记恰好出现一次。
- 阅读数据校验失败后，已通过哈希验证的 PDF 仍可在保护模式下阅读。保护模式停止标注及
  笔记写入，保留原件。独立的有效书签和阅读状态仍可保存。
- 正式写入统一使用 schema 4。schema 3 只接受既有类型和样式。首次实际编辑在发布修改前
  确认升级，通过检查后备份并建立合法 schema 4 基线，再继续本次修改和正常自动保存。
  显式提交笔记时也可把升级和笔记一起原子提交。取消、失败或无实际修改保留原始文件。
- 保存前创建并校验唯一的 `annotations.json.schema3-*.bak`，确认期间和备份后均重新检查
  原文件指纹。schema 1、2 及未知版本的阅读数据保持受保护。
- 笔记、树、关联的修改与标注修改共用同一保存事务：外部修改指纹不一致时拒绝覆盖；
  `QSaveFile` 原子写入失败时保留内存中的未保存状态。
- 书库统计的 `note_count` 取 `notes` 数组长度，`annotation_count` 取 `annotations`
  数组长度。

## 7. 阅读状态与历史

`state/reading.json`：

```json
{
  "format": "pano-reading-state",
  "schema_version": 1,
  "books": {
    "0e9b4d3a-6f6f-4c86-9d5c-1f0b2f46f1a1": {
      "page_index": 1,
      "page_point": [297.64, 421.13],
      "zoom": 1.5,
      "zoom_mode": "fixed",
      "layout_mode": "continuous",
      "first_page_alone": true,
      "rotation": 90,
      "updated_at": "2026-11-27T08:40:00.000Z"
    }
  }
}
```

`zoom_mode` 为 `fixed`、`fit_width` 或 `fit_page`；`layout_mode` 为 `single`、
`continuous`、`facing` 或 `continuous_facing`，旧数据缺省为 `continuous`；
`first_page_alone` 仅影响双页布局，旧数据缺省为 `true`；`rotation` 只能为
0/90/180/270。`page_point` 是可选的阅读锚点，单位为**未旋转页面 pt**，表示打开时
视口中心所在的页面位置；省略或无效时回退到 `page_index` 的页首，兼容 Phase 1 旧
数据。无状态或状态无效时回到第一页、连续单页、固定比例。

页面切换、缩放、旋转和同页滚动会更新阅读状态；滚动只更新阅读状态，不重写标注文件。

`state/history.json` 保存每本书最近一次阅读时间：

```json
{
  "format": "pano-reading-history",
  "schema_version": 1,
  "books": {
    "0e9b4d3a-6f6f-4c86-9d5c-1f0b2f46f1a1": "2026-11-27T08:40:00.000Z"
  }
}
```

### 7.1 书签

`books/<book>/bookmarks.json`：

```json
{
  "format": "pano-bookmarks",
  "schema_version": 1,
  "book_id": "0e9b4d3a-6f6f-4c86-9d5c-1f0b2f46f1a1",
  "bookmarks": [
    {
      "id": "4f1c2e5a-0b7a-4d0e-9b2a-3c5d6e7f8a90",
      "title": "第 3 页",
      "page_index": 2,
      "position": {"x": 297.64, "y": 421.13},
      "created_at": "2026-11-28T08:00:00.000Z"
    }
  ]
}
```

`page_index` 从 0 开始，`position` 为未旋转页面 pt 坐标；书签文件按书籍目录独立保存，
`book_id` 必须与 `document.json` 一致。文件不存在视为空书签；外部修改检测和
`QSaveFile` 原子写入与标注相同。Phase 1 旧书库没有该文件时保持为空，不自动创建，
直到用户第一次添加书签。首次保存时若目标文件已出现，保留已有文件并报告冲突。
读取时校验整个书签数组，遇到重复 ID、无效页码或格式错误的条目时暂停书签编辑，
保留原始文件，原文仍可阅读。

## 8. 本机配置

本机配置不放进书库，避免随书库同步或分享：

- `general.json`：`format: pano-settings-general`，包含主题键、界面字号、编辑器字号、阅读字号、图标大小、笔记默认编辑视图、书库启动方式、
  恢复打开标签、自动保存秒数、默认导入方式、书库封面/列表视图、默认布局、默认缩放
  模式、首页单独、页间距和滚轮翻页。`wheel_turns_page` 新安装默认 `true`，用户显式保存的
  `false` 必须保持不变；滚轮翻页只影响非连续布局。
- `workspace.json`：`format: pano-settings-workspace`，schema 2。记录默认书库、上次成功打开
  的书库、各入口的阅读标签以及书库三栏、阅读器左右栏与 Ribbon 折叠状态。
- `tools.json`：`format: pano-tool-presets`，按工具保存新标注预设和橡皮半径；不属于书库，不随
  书库分享。字段与该工具的 `AnnotationStyle` 一致（含 `line_style` 与
  `stroke_enabled`），缺省工具使用内置默认值。
- `sources.json`：`format: pano-local-sources`，按书库 ID 保存映射模式书籍的本机源文件
  覆盖路径：

```json
{
  "format": "pano-local-sources",
  "schema_version": 1,
  "libraries": {
    "<library id>": {
      "source_overrides": {
        "<book id>": "/home/user/papers/moved.pdf"
      }
    }
  }
}
```

覆盖路径只改变本机解析结果，不写回 `document.json`，因此共享书库时不会把本机绝对
路径带给其他设备。

### 8.1 书库启动与工作区迁移

`general.json` 的 `startup_mode` 为 `last_library`、`default_library` 或 `choose_library`。
未保存该字段时，旧 `restore_last_library` 的 `true` 使用上次书库，`false` 显示选择页。
`restore_open_tabs` 单独决定启动及切换时是否加载阅读标签。`general.json` 维持 schema 1，
并写出兼容的 `restore_last_library` 布尔值。

`workspace.json` 的 `last_library`、`default_library` 指向 `libraries` 内的本机 `entry_id`，
空字符串表示未设置。每条入口包含 `entry_id`、`library_id`、`path`、`display_name`、
`last_book_id`、`open_books` 和可选 `last_used`。按实际绝对目录去重，Windows 比较忽略大小写，
同一 Library ID 的不同目录仍可有独立入口。`library_id` 来自经核对的真实清单。

旧 schema 1 的 `last_library` 路径、`last_book_id` 和 `open_books` 在内存中合并为一个入口，
首次成功打开后记录核实的 Library ID。写入 schema 2 前，程序在同一配置目录保存并校验
`workspace.json.schema1-<UUID>.bak`。无法解析、未知版本或检测到外部变化时保护原文件。
旧版 PANO 需要使用备份恢复旧工作区，迁移后新增的入口与标签不会随旧备份回退。
本机工作区的迁移与书库、阅读和归档协议相互独立。

工具预设示例：

```json
{
  "format": "pano-tool-presets",
  "schema_version": 1,
  "presets": {
    "pencil": {
      "stroke_color": "#ff344054",
      "stroke_width_pt": 1.5,
      "fill_color": null,
      "opacity": 1.0,
      "blend_mode": "normal"
    },
    "highlighter": {
      "stroke_color": "#cc45b9e6",
      "stroke_width_pt": 12,
      "fill_color": null,
      "opacity": 0.8,
      "blend_mode": "multiply"
    }
  }
}
```

未知 `schema_version` 或损坏的 `tools.json` 只告警并保留原文件，不静默覆盖；缺失时
使用内置默认值。

## 9. 完整性、锁与外部修改

- 打开书库时严格校验 `library.json` 的格式、版本、目录及唯一身份。书架、阅读位置、历史
  和本机覆盖分别校验。任何辅助文件异常时保留原件，并暂停依赖该文件的写入。
- 书库打开期间持有 `.pano.lock`；另一个实例打开同一书库必须失败并给出明确提示。
- 书库 JSON 写入前比较打开时记录的哈希；外部修改或删除后拒绝写入，不覆盖外部内容。
- `annotations.json` 额外记录打开时的 SHA-256；保存前若文件被外部修改，本次保存失败、
  保留未保存状态，要求重新打开书籍，避免覆盖外部内容。
- 源 PDF 始终只读；PANO 不修改源文件，也不把标注写回 PDF。
- 删除书籍前必须确认；永久删除只删除书库内拷贝的书籍目录，映射模式的外部 PDF 保留。
- 旧 Demo 的 `.pano` 数据不会自动迁移；需要时由用户显式处理。

## 10. 笔记阅读报告与 ZIP 导出

报告是派生数据，不是新的笔记真相来源，也不写回 `annotations.json`。

- 整书报告：`<book>/export/report/report.md` 与 `<book>/export/report/assets/`。分组/单篇报告在
  `<book>/export/` 下建立临时目录，窗口关闭/刷新时清理；不得把临时目录当成正式报告。
- 生成顺序严格使用 `NoteTree` 的正式 `childIds()` 顺序；UI 的排序/过滤/展开状态不参与
  报告。书为一级标题，根分组为二级，子层级依次递增；笔记正文标题相对笔记标题偏移，
  超过六级时降级为合法列表标题。
- 来源页只在笔记关联标注时写入，格式 `*原文：第 N 页*`，N 为 1-based；独立笔记不写
  伪造页码。空分组在整书/分组报告中省略；用户明确选择空分组时保留标题和
  `*（暂无笔记）*` 占位。
- 图片只允许书库 `assets/` 内的普通文件；引用规范化后为 `assets/文件名`，报告发布时
  只复制实际引用的资源。绝对路径、盘符、UNC、`..` 越界、符号链接、缺失/损坏/超限
  资源均拒绝发布，不得生成缺图报告。数学公式渲染为文档资源，不写入 `assets/`。
  笔记 Markdown 导出和报告使用与预览相同的 Markdown 语法识别图片引用，并仅复制所选
  范围实际引用的本地图片。
- 发布使用 `<book>/export/` 下的唯一临时目录；全部校验成功后才替换旧报告。失败时
  旧报告保持不变，并在窗口标记“内容已过期”。清理只能删除带 PANO 标记且经校验的
  派生目录，禁止递归删除未知目录或越界路径。
- 报告目录内部包含 `.pano-report` 标记文件，内容为
  `{"format":"pano-report","schema_version":1,"kind":"book|review"}`。该文件是内部
  归属标记，不进入 ZIP、不进入用户笔记，也不能被当作报告正文。整书固定报告只接受
  `kind=book`；分组/单篇临时报告使用 `kind=review`。没有标记的旧 `export/report/`
  视为未知目录，发布前拒绝覆盖，必须由用户先备份或移除。
- ZIP 默认文件名 `<书或范围>_阅读报告.zip`，包内只有一个安全顶层目录（`<名称>_阅读笔记/`），
  其中包含 `report.md` 与 `assets/`。条目必须为 UTF-8 相对路径，禁止绝对路径、`..`、
  符号链接、重复条目和覆盖已有目标；ZIP 先写临时文件再发布。
- Ribbon 和报告窗口都从当前已提交的书、分组或笔记生成 ZIP，使用独立的报告临时目录，
  导出完成后清理。整书报告查看与刷新继续发布到正式报告目录。

## 11. 兼容性与阶段边界

- Phase 1.1 沿用上述格式并增加可选的阅读锚点与本机工具预设；未知字段在读取时忽略，
  未知 `format`/`schema_version` 拒绝。
- 标注文本选区限制在单页；不支持跨页选择、扫描 PDF OCR、PDF 导出。
- 公式使用 JKQTMathText；不支持的 TeX 命令以源码或安全占位显示，不静默伪造结果。
- 笔记报告/ZIP 是 Phase 3.3 新增派生能力；旧书库没有 `export/` 目录时按空报告处理，
  首次生成后创建，不修改既有标注数据。
