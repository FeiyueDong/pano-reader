# Phase 4.0.3.2 正式 Ribbon 迁移记录

## 交付范围

- 正式主窗口使用 SARibbon v2.9.8 静态库、系统原生边框和紧凑三行布局。五个固定标签随无书库、书库和阅读场景联动，回到阅读时恢复上次使用的阅读相关标签。右侧提供保存、撤销、重做、选择、设置和折叠操作。折叠保存在本机 `workspace.json`。
- 阅读 Ribbon 与共享状态栏复用页码、缩放、连续阅读、分页、旋转、历史及侧栏命令。搜索和书签通过正式阅读器接口执行。全屏收起 Ribbon、文档标签、侧栏与状态栏。
- 标注页常用工具直接展示，单向和双向箭头使用一个记住上次选择的分裂按钮。七槽快捷颜色用正式工具形状预览。Ribbon 样式编辑通过工具预设，右侧格式面板通过原有对象编辑和撤销机制。切换文档时处理旧工作区待提交的预设和临时交互。
- 笔记 Ribbon 和笔记树右键菜单共用工作区命令。整书、分组与单篇报告沿用原报告范围，ZIP 从报告窗口导出，Markdown 和 JSON 调用现有导出接口。独立笔记编辑器继续处理草稿提交。
- 正式目标与 Ribbon Demo 共享依赖规则。两套准备脚本核验固定 SHA-256，使用同一 Qt SDK 编译静态库。使用上游未修改的源码和资源，维持 `annotations.json` schema 3 和现有书库事务。

## 构建环境与命令

本机使用 Arch Linux x86_64、GCC 16.2.1、Qt 6.12.0 GCC SDK、xmake 3.1.2、CMake 4.5.1 和 Ninja 1.13.2。下列命令的 `qt` 使用该 SDK 的本地安装前缀。

```bash
scripts/fetch-saribbon-linux.sh "$qt" debug
xmake f -c -m debug --qt="$qt" \
  --build_tests=n --build_tools=n --build_demo=n --build_markdown_demo=n --build_ribbon_demo=n
xmake -j4

xmake f -c -m debug --qt="$qt" \
  --build_tests=y --build_tools=n --build_demo=y --build_markdown_demo=y --build_ribbon_demo=y
xmake -j4
```

Linux 脚本使用本地缓存的 v2.9.8 归档，完成 SHA-256 核验、静态库构建和安装。重复执行命中安装记录。正式目标、探针和三个 Demo 构建通过。ELF 动态依赖检查显示正式程序包含 SARibbon 初始化符号，运行时依赖中无 SARibbon 共享库。另用临时前缀验证缺失 SARibbon 和 Qt SDK 记录不匹配时正式构建给出诊断，其中缺失前缀对归档 PDF 与 Markdown Demo 的独立目标构建无影响。

## 离屏回归

各探针使用独立的 `/tmp` 运行目录、Qt 配置及临时书库，以 `QT_QPA_PLATFORM=offscreen` 运行。

| 探针 | 结果与覆盖 |
| --- | --- |
| `pano-phase1-probe` | 通过。保存、重开、多文档恢复、Ribbon 场景及切换时处理待提交工具预设 |
| `pano-phase2-probe` | 通过。资源加载、分裂按钮、页码同步、折叠后的旋转快捷键、溢出滚动、布局、全屏、标注和阅读操作 |
| `pano-theme-probe` | 通过。主题应用、设置预览和取消恢复 |
| `pano-note-probe`、`pano-report-probe` | 通过。笔记 schema 3、草稿、关联、撤销、报告、导出与发布 |
| `pano-interaction-probe` | 通过。文本与区域选择及浮动操作 |
| `pano-library-probe`、`pano-coordinate-probe`、`pano-text-geometry-probe` | 通过。书库、坐标和选区几何 |

## 实施取舍与待验收项

- 沿用现有箭头工具预设。箭头端点定制通过已有右侧对象格式面板完成。
- 使用 SARibbon 分组滚动处理窄窗口。四套主题下的实际桌面布局、高 DPI、原生标题栏、最大化和折叠恢复，按阶段文档的人工清单验收。离屏截图由原有探针产生。
- Windows MSVC x64 的构建、CRT 匹配和应用启动待验证。正式应用和独立 Demo 的桌面运行交由用户按阶段文档验收。
