# Phase 4.0.3.2.1 Ribbon 布局与工具状态精修记录

## 修改

- 旋转和页面布局采用 SARibbon 原生两行按钮。页面导航分为两行翻页按钮、居中的页码输入及一列导航历史。抓手、框选和文字选择移到交互工具组，全屏移到工作区。
- 首页、末页、逐页翻页和历史导航分别采用双箭头、单尖括号和带柄箭头。底栏继续共用翻页 QAction。补齐适合宽度、半周旋转、旋转复位、首页单独显示和笔记上移/下移的图标资源。
- 标注属性分组与内部控件共用工具能力判断。选择、抓手、框选、文字选择和无活动文档时收起两组。橡皮只显示半径所在的工具样式组。属性组仍用原有容器和宽度，显隐变化时更新分类布局及分隔线，并限制滚动偏移至新的有效范围。
- 框选不再关联预设 ID。颜色能力要求合法且支持颜色的 ID，样式编辑依旧保存到触发修改时的合法工具。框选右键菜单继续用原有默认标注样式，区域浮动操作继续用原有矩形和区域高亮样式规则。

## 本机验证

使用 Arch Linux x86_64、GCC 16.2.1、Qt 6.12.0 GCC SDK、xmake 3.1.2 和已有 SARibbon v2.9.8 静态安装。以下 `qt` 为本机 Qt SDK 前缀。

```bash
xmake f -c -m debug --qt="$qt" \
  --build_tests=n --build_tools=n --build_demo=n --build_markdown_demo=n --build_ribbon_demo=n
xmake -j4
xmake f -c -m debug --qt="$qt" \
  --build_tests=y --build_tools=n --build_demo=n --build_markdown_demo=n --build_ribbon_demo=n
xmake -j4
```

正式构建和启用探针的构建均通过。九个新增 SVG 的 XML 与 QRC 注册完成静态检查。下列探针以 `QT_QPA_PLATFORM=offscreen` 在各自的 `/tmp` 目录运行，Qt 配置和测试书库均在临时目录。

| 探针 | 结果 |
| --- | --- |
| `pano-phase1-probe` | 通过。验证多文档与书库切换时的属性分组、工具状态和待提交预设 |
| `pano-phase2-probe` | 通过。验证状态栏共享翻页命令与图标、工具能力与属性显隐、收起后的宽度和分隔线、滚动范围，以及既有阅读、标注和全屏操作 |
| `pano-interaction-probe` | 通过。验证区域选择、区域图片和浮动标注操作 |
| `pano-theme-probe` | 通过。验证主题应用、设置预览和取消恢复 |

阅读页的实际排列、窄窗口、字号、高 DPI、主题下的图标辨识和框选右键交互留待桌面验收。离屏探针保留已有截图输出。Windows MSVC x64 构建和运行待验证。
