# PANO Ribbon 集成 Demo

用于验证 SARibbon 在 PANO 的 Qt Widgets 与 xmake 环境中的集成。Demo 在根工程下通过 `--build_ribbon_demo=y` 启用，目标名为 `pano-ribbon-demo`。其中的书库、文档与笔记均为内存中的示例，不访问真实书库、PDF 或 PANO 配置。验证记录见 [Phase 4.0.3.1 结果](../../docs/development/log/phase4.0.3.1-results.md)。

## 固定依赖

- [SARibbon v2.9.8](https://github.com/czyt1988/SARibbon/releases/tag/v2.9.8)，提交 `26c8e0b22f904c23a0acbefb5b61f3358e1c47bb`。使用上游 CMake 构建 `SARibbonBar` 静态库，源码无本地修改。MIT 许可文本随本目录保留。 [LICENSE-SARibbon](LICENSE-SARibbon)
- SARibbon 与 Demo 使用同一套 Qt 6 SDK，链接 Qt Core、Gui、Widgets、Svg。示例、上游测试、QWindowKit 和子模块自动拉取均关闭。
- 下载源码是显式准备步骤。xmake 检查安装前缀的头文件及静态库文件。默认前缀是 `build/deps/saribbon/<平台>-<架构>-<模式>/install`，也可用 `SARIBBON_ROOT` 指向匹配的静态安装。切换 Qt SDK 或编译器时要重新构建对应前缀。同一前缀只供一种工具链和构建模式使用。

## Linux

从仓库根目录执行，Qt 路径替换为当前项目实际使用的 GCC SDK。

```bash
qt=/path/to/Qt/6.x.y/gcc_64
deps=build/deps/saribbon
variant="$deps/linux-x86_64-debug"
mkdir -p "$deps"
curl -fL https://codeload.github.com/czyt1988/SARibbon/tar.gz/refs/tags/v2.9.8 \
  -o "$deps/SARibbon-v2.9.8.tar.gz"
sha256sum "$deps/SARibbon-v2.9.8.tar.gz"
tar -xzf "$deps/SARibbon-v2.9.8.tar.gz" -C "$deps"

cmake -S "$deps/SARibbon-2.9.8" -B "$variant/build" -G Ninja \
  -DCMAKE_BUILD_TYPE=Debug -DCMAKE_PREFIX_PATH="$qt" \
  -DCMAKE_INSTALL_PREFIX="$PWD/$variant/install" -DCMAKE_INSTALL_LIBDIR=lib \
  -DSARIBBON_BUILD_STATIC_LIBS=ON -DSARIBBON_BUILD_EXAMPLES=OFF \
  -DBUILD_TESTS=OFF -DSARIBBON_USE_FRAMELESS_LIB=OFF \
  -DSARIBBON_QWK_AUTO_INIT_SUBMODULE=OFF -DSARIBBON_INSTALL_IN_CURRENT_DIR=OFF
cmake --build "$variant/build" --parallel 4
cmake --install "$variant/build"

xmake f -c -m debug --qt="$qt" \
  --build_tests=n --build_tools=n --build_demo=n \
  --build_markdown_demo=n --build_ribbon_demo=y
xmake build -j4 pano-ribbon-demo
xmake run pano-ribbon-demo
```

本次下载的 tar.gz 的 SHA-256 为 `285a3727efbbbc829dd5632ab13dc4234b09725bf1cc82c93b969494b81b20fd`。Debug 安装使用 `lib/libSARibbonBard.a`。如切换 Release，使用 `linux-x86_64-release` 前缀，CMake 采用 `Release`，xmake 采用 `-m release`。

## Windows MSVC x64

下面以 Visual Studio 2022、Release 和 MSVC x64 的 Qt SDK 为例。此环境待实际验证。Debug 改用 `windows-x64-debug` 前缀、`--config Debug` 和 `-m debug`，此时使用 `SARibbonBard.lib` 与 `/MDd`。Release 使用 `SARibbonBar.lib` 与 `/MD`。

```powershell
$qt = 'C:\Qt\6.x.y\msvc2022_64'
$deps = Join-Path $PWD 'build\deps\saribbon'
$variant = Join-Path $deps 'windows-x64-release'
New-Item -ItemType Directory -Force $deps | Out-Null
curl.exe -fL https://codeload.github.com/czyt1988/SARibbon/tar.gz/refs/tags/v2.9.8 -o "$deps\SARibbon-v2.9.8.tar.gz"
Get-FileHash "$deps\SARibbon-v2.9.8.tar.gz" -Algorithm SHA256
tar.exe -xzf "$deps\SARibbon-v2.9.8.tar.gz" -C $deps

cmake -S "$deps\SARibbon-2.9.8" -B "$variant\build" -G 'Visual Studio 17 2022' -A x64 `
  "-DCMAKE_PREFIX_PATH=$qt" "-DCMAKE_INSTALL_PREFIX=$variant\install" -DCMAKE_INSTALL_LIBDIR=lib `
  '-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded$<$<CONFIG:Debug>:Debug>DLL' `
  -DSARIBBON_BUILD_STATIC_LIBS=ON -DSARIBBON_BUILD_EXAMPLES=OFF `
  -DBUILD_TESTS=OFF -DSARIBBON_USE_FRAMELESS_LIB=OFF `
  -DSARIBBON_QWK_AUTO_INIT_SUBMODULE=OFF -DSARIBBON_INSTALL_IN_CURRENT_DIR=OFF
cmake --build "$variant\build" --config Release --parallel 4
cmake --install "$variant\build" --config Release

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
