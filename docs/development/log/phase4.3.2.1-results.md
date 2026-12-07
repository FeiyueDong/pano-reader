# Phase 4.3.2.1 实施记录

## 基线与构建环境

开发基线为 `main` 的 `80c3a84394cda3cc01116fa5f2434f7d8b24798a`。A 批先验证基线构建，
B/C 批同时更新正式读写端和对应数据样例，D 批完成回归及规范更新。改动保留在当前工作树。

Linux x86_64 使用 GCC 16.2.1、xmake 3.1.3、Qt 6.12.0、SARibbon 2.9.8 静态库、系统 MD4C
0.6.0 及 JKQT 5.0.0。基线首次配置后缺少 Release 模式的 SARibbon 静态库，从本机已缓存并通过
SHA-256 校验的固定版本源码构建后，原基线 `xmake -j4` 通过。构建仍可见基线已有的 GCC
关于 `MainWindowOpen.cpp` 异步回调中原子读取的优化警告。

## 软件版本与数据版本

软件版本在 [VERSION](../../../VERSION) 维护。xmake 通过自身 Lua 解释器验证文件，用
`set_version()` 设置工程版本，配置或构建时从模板生成 `BuildVersion.h`。生成文件按平台、
架构和构建模式放入构建目录，只在内容改变时替换，C++ 目标通过 `pano-common` 访问。
[Version.cpp](../../../src/common/Version.cpp) 独立定义当前全局数据版本 `0.1.0`。

命令行、关于窗口和归档 `application_version` 都使用软件版本。“关于 PANO”列出项目主页、
PANO 原创代码的 MIT 授权范围和 Qt 版本。诊断同时提供数据版本、Qt 运行时、构建模式、
平台及架构、编译器和可用的 Git 提交。关于和诊断文本已核对源码并随正式程序编译。

## 协议入口

| 文件或对象 | `format` |
| --- | --- |
| 书库索引 `library.json` | `pano-library` |
| 书籍清单 `document.json` | `pano-document` |
| 标注、笔记和树 `annotations.json` | `pano-annotations` |
| 书签 `bookmarks.json` | `pano-bookmarks` |
| 书架 `shelves/shelves.json` | `pano-bookshelves` |
| 阅读位置 `state/reading.json` | `pano-reading-state` |
| 阅读历史 `state/history.json` | `pano-reading-history` |
| 本机 PDF 源映射 `sources.json` | `pano-local-sources` |
| 通用配置 `general.json` | `pano-settings-general` |
| 多书库工作区 `workspace.json` | `pano-settings-workspace` |
| 工具预设 `tools.json` 与配置包内工具组 | `pano-tool-presets` |
| 单书包及整库备份 `manifest.json` | `pano-book-package`、`pano-library-backup` |
| 软件偏好包 `.panoconfig` | `pano-settings-export` |
| 书籍导入和永久删除事务 | `pano-book-import-operation`、`pano-delete-operation` |
| 报告目录归属标记 `.pano-report` | `pano-report` |
| 独立笔记 JSON 导出 | `pano-notes-export` |
| 标注剪贴板 JSON | `pano-annotation-clipboard` |

上述协议由 [DataCompatibility](../../../src/common/DataCompatibility.cpp) 共用格式与版本检查。
PDF、PNG、Markdown、ZIP 容器、Qt 自有设置及历史 Demo 各自沿用其格式。性能探针
`pano-performance-result` 是可选测量报告，有独立的样本结构，在环境信息中记录生成时的软件
版本和数据版本。历史清单和标注备份按原件识别，作为历史副本而非可编辑清单读取。

0.1.0 使用原有完整书籍清单、内容标注、笔记树及多书库结构。移除了清单、标注和工作区的
开发期迁移、升级确认与备份生成逻辑。通用配置由 `startup_mode` 决定启动行为；
`.panoconfig` 延续既有的布尔偏好交换语义。仅在正式成员版本有效时允许收录和发布归档，
原有缺失书架经确认处理及单书辅助状态经确认省略的流程继续适用。

## Linux 验证

- Release 探针和诊断工具均编译。library、exchange、phase1、phase2、note、report、theme、
  coordinate、text-geometry、interaction 十项现有探针全部通过。使用离屏 Qt、各自的临时书库
  和独立配置目录，并用 `PANO_PROBE_NO_SCREENSHOTS=1` 关闭证据截图。
- 验证旧书库索引、清单、标注、工作区和工具配置时，比较原始字节或哈希。合法数据通过常规写入、
  会话恢复及完整和轻量包的往返验证。
- 未知版本、冲突头部及非法版本字符串被拒绝。带当前清单版本和有效成员哈希的归档仍会拒绝
  旧标注成员。未知删除事务保留暂存目录，旧报告标记无法授权替换报告。
- 已恢复关闭测试、诊断工具及三个 Demo 的 Release 配置。正式 `xmake -j4` 通过，从独立目录
  查询正式二进制得到 `PANO 0.1.0`。
- 在含空格和括号的无 Git 源码副本中完整构建成功。仅修改副本内 `VERSION` 后直接增量构建，
  版本输出由 `PANO 0.1.0` 变为 `PANO 0.1.7`；还原后再次输出 `PANO 0.1.0`。
  空文件、带 `v` 前缀的非法值和额外空行均触发明确的配置错误；合法 CRLF 换行通过。
- `git diff --check`、现行规范 JSON 样例的解析及相对文档链接检查通过。

当前规范已更新 [版本与数据兼容性](../../specification/version-compatibility.md)、
[书库与本机数据格式](../../specification/phase1-data-formats.md) 和
[书库数据交换协议](../../specification/data-exchange-formats.md)。普通维护更新使用 `VERSION`，
数据兼容契约变化须更新公共数据版本及实际受影响的规则。旧开发版原件继续使用原程序访问。

Windows/MSVC 构建、实机与 DPI 视觉验收留待发布候选阶段。本轮使用探针的常规工况，
扩展 ZIP64 大文件工况与完整性能矩阵留作专项检查。正式分发、许可证材料审查、
发布包及标签属后续阶段。
