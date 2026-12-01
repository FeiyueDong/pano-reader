# 书库数据交换协议

`.panobook` 与 `.panolib` 使用标准 ZIP/ZIP64。后缀用于文件选择，协议类型由
`manifest.json` 确认。压缩包不提供签名或加密，SHA-256 用于完整性校验。

## 归档清单 schema 1

- `format` 为 `pano-book-package` 或 `pano-library-backup`。
- `schema_version` 为 1，`application_version` 为生成程序版本，`created_at` 为 UTC ISO 时间。
- `mode` 为 `full` 或 `light`。完整归档逐本收录并验证 PDF，轻量归档主动省略 PDF。
- 单书包的顶层身份字段为 `book_id`，整库包使用 `library_id`。
- `books` 的每项记录 `book_id`、`directory` 和 `source`。源对象包含 `mode`、
  `sha256`、`size_bytes`、`included`、`archive_path`，可带路径提示 `original_path`。
  完整包的 PDF 位于各书目录的 `source.pdf`。轻量包中 `included` 为 false，
  `archive_path` 为 null。
- `files` 包含清单以外的全部普通文件，每项的 `path`、`size_bytes` 和 `sha256` 与
  归档中的实际解压字节对应。可选的 `warnings` 保存已确认的数据缺失或保护诊断。

## 单书包文件

- `book/document.json` 为必需文件。正式的 `annotations.json`、`bookmarks.json`、
  `cover.png` 和 `book/assets/` 按存在情况收集。仅属于未提交草稿的资源会排除。
- `state/reading.json` 和 `state/history.json` 使用原有格式的单书子集。
- 可包含已识别的 schema 1 清单或 schema 3 标注原始备份。正式归档命令默认省略历史副本。
- 独立导入保留原书 ID。遇到同 ID 时默认保留旧书，可明确选择用新 ID 导入独立书籍。
  必须安全重映射活动清单、标注及书签的归属。保护数据无法安全重映射时禁止独立副本。
- 完整包导入默认使用拷贝模式。轻量包保留缺失的内部源文件，或按书籍清单 schema 3 建立
  待定位的映射记录。原路径只作为匹配提示。读写时不应用归档中的设备覆盖。
- 单书索引发布后，辅助状态写入失败保留可诊断的 `.pending-import/` 事务记录。中断后
  诊断列出记录与临时目录，保留原件供检查。

## 路径及资源边界

成员使用严格 UTF-8 相对路径，拒绝越界、盘符、UNC、反斜杠、控制符、Windows 保留名、
尾随空格或点、大小写或 Unicode 规范化冲突、重复成员、文件与目录冲突、链接和特殊文件。
单段最多 255 UTF-8 字节，路径最多 1024 字节。归档最多 50000 个数据成员，
单成员最多 64 GiB，合计最多 1 TiB，清单最多 16 MiB。解包使用目标文件系统中的私有
目录，核验实际字节数、CRC 和 SHA-256 后才能发布。归档先在目标同目录临时写入并重新
读取校验，目标须在受管理书库之外且不存在。读取或写入失败保留原始书库与归档。

不收集设备的 `sources.json`、工作区偏好、锁、缓存、派生报告及未解决的事务目录。
可识别归属但受保护的阅读原件允许保持字节并提示。核心身份无法确认或含不安全成员时
停止操作。书籍及阅读数据格式见 [书库文件规范](phase1-data-formats.md)。

## 整库备份与恢复

整库归档含原样的 `library.json`、`shelves/shelves.json` 和存在的阅读状态及历史。
`books/` 下的成员沿用索引中的相对目录，包含所有书籍和回收站记录，并保留可识别的协议
原始备份。备份期间暂停正式写入，核验成员字节及书库索引，再发布归档。已保存阅读成果与
未提交草稿分别处理。

恢复只发布到尚不存在的新目录，保留 Book ID。迁移或灾难恢复可保留 Library ID，长期
独立使用可生成新的 Library ID。完整恢复的 PDF 统一位于各书的 `source.pdf`，使用拷贝
模式。轻量恢复不采用旧设备的映射覆盖，原路径仅作为批量重定位线索。异常辅助数据可在
明确确认后保持原始文件并通过保护模式使用。身份、成员、哈希或路径不可信时拒绝恢复。

## 软件偏好交换

`.panoconfig` 是不超过 1 MiB 的 UTF-8 JSON。顶层为 `format: pano-settings-export`、
`schema_version: 1` 与 `categories`。支持下列类别，可单独选择应用。

| 类别 | 导入内容 |
|---|---|
| `appearance` | 主题、界面字体大小、编辑字体大小、阅读字体大小和图标尺寸 |
| `behavior` | 编辑预设视图、恢复会话开关、自动保存间隔、PDF 导入默认值、封面视图及阅读布局偏好 |
| `tools` | schema 1 的工具预设、橡皮半径、内容样式和逐工具七槽快捷颜色 |

偏好交换不含窗口几何、当前书库绝对路径、书籍 ID、最近打开标签、源路径覆盖或阅读数据。
导入前验证类别、类型、范围和版本。提交仅修改已选配置，出现多文件发布失败时尝试回滚，
必要时保留原始配置文件供恢复。
