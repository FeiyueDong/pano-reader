# PANO Ribbon 集成 Demo

用于验证 SARibbon 在 PANO 的 Qt Widgets 与 xmake 环境中的集成。Demo 在根工程下通过 `--build_ribbon_demo=y` 启用，目标名为 `pano-ribbon-demo`。其中的书库、文档与笔记均为内存中的示例，不访问真实书库、PDF 或 PANO 配置。验证记录见 [Phase 4.0.3.1 结果](../../docs/development/log/phase4.0.3.1-results.md)。

## 构建

Demo 和正式程序共用 [构建指南中的 SARibbon v2.9.8 静态安装](../../docs/build.md#环境与依赖)。
Qt SDK、架构、编译模式必须与该安装匹配。MIT 许可文本见 [LICENSE-SARibbon](LICENSE-SARibbon)。

```bash
qt=/path/to/Qt/6.x.y/gcc_64
scripts/fetch-saribbon-linux.sh "$qt" debug
xmake f -c -m debug --qt="$qt" \
  --build_tests=n --build_tools=n --build_demo=n \
  --build_markdown_demo=n --build_ribbon_demo=y
xmake build -j4 pano-ribbon-demo
xmake run pano-ribbon-demo
```

Windows MSVC x64 从根目录运行以下命令。Windows 下的 Demo 待验证。

```powershell
$qt = 'C:\Qt\6.x.y\msvc2022_64'
powershell -ExecutionPolicy Bypass -File scripts\fetch-saribbon-windows.ps1 -QtDir $qt -Mode Release
xmake f -c -p windows -a x64 -m release --qt="$qt" `
  --build_tests=n --build_tools=n --build_demo=n `
  --build_markdown_demo=n --build_ribbon_demo=y
xmake build -j4 pano-ribbon-demo
xmake run pano-ribbon-demo
```

## 验证操作

- 书库标签可切换封面和列表，双击条目进入两个模拟阅读标签之一。分别调整页码、缩放、布局和旋转，再来回切换标签。书库环境下可以查看阅读与笔记页的禁用状态。
- 在“标注”页打开线工具的下拉箭头，选中箭头或折线。切换到“选择”后再次点击线工具的主按钮，观察上次线工具及其图标。七个颜色槽和当前颜色在同一面板中。
- 右上方提供外观、布局和折叠入口。外观可选 PANO 四套配色、SARibbon 两套内置配色、11 pt 和 15 pt。布局可切换紧凑三行、紧凑两行和宽松三行。缩窄窗口观察分组滚动，双击 Ribbon 标签可切换折叠。
- `Ctrl+O` 打开示例，`Ctrl+F` 聚焦当前文档的目录筛选。将焦点放入页码后也可测试这些快捷键。`F11` 进入或退出全屏，`Esc` 从全屏恢复。带快捷键的 QAction 在控制台以 `[Ribbon Demo]` 记录触发，便于核对次数。

默认采用 `UseNativeFrame | UseRibbonMenuBar` 和紧凑三行。宽松三行用于观察上游布局的高度代价。页码、缩放、布局和旋转只更新示例状态，不渲染 PDF。关闭 Demo 后可以在根目录将 `--build_ribbon_demo` 恢复为 `n`，其他可选目标各自独立。
