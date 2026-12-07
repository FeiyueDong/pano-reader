# 构建 PANO

在仓库根目录使用 xmake 3.x 和 C++20。默认目标 `pano-reader` 链接内部静态模块，
测试、工具和三个历史 Demo 均需显式开启。普通构建使用本地依赖。

## 环境与依赖

- Linux 参考环境为 Arch Linux x86_64 / GCC 16。Windows 使用 MSVC x64、Windows SDK
  和 Visual Studio 的 C++ 桌面开发工作负载。两端都需要 Qt Widgets、Qt PDF、Qt SVG 和 Qt XML。
  本轮 Linux 使用 Qt Base／SVG 6.12.0 及同 SDK 的 Qt PDF 6.140.0。Qt PDF 可以作为独立扩展
  安装，应核对扩展与所选 Qt SDK 的兼容性。指定 Qt 前缀可避免误用系统 Qt。
- SARibbon 固定 v2.9.8，以静态库链接，需与应用使用同一 Qt SDK、架构和构建模式。
  依赖脚本校验固定归档的 SHA-256，Linux 需 CMake、Ninja，Windows SARibbon 脚本使用
  Visual Studio 生成器；识别 Visual Studio 2026 至少需要 CMake 4.2。
- 笔记需要 MD4C 0.6.0、`md4c-html`、JKQTMathText 与 JKQTCommon。Linux 的验证环境
  使用 Arch 系统 MD4C 和发行包中的 JKQT 5.0.0 系列；Windows 默认使用仓库脚本准备
  两组静态库。miniz 3.1.0 在仓库内，由正式目标编译。

### Linux

先安装带开发头文件和 HTML 渲染库的 MD4C（Arch 可用 `sudo pacman -S md4c`）。
`pkg-config --exists md4c-html` 可确认可用性。JKQT 准备脚本从 Arch 包解出库和头文件。
可用 `JKQT_PKG_URL` 指定要用的发行包。

```bash
qt=/path/to/Qt/6.12.0/gcc_64
mode=release     # Debug 构建设为 debug
bash demo/markdown/tools/fetch-deps.sh
bash scripts/fetch-saribbon-linux.sh "$qt" "$mode"
xmake f -c -m "$mode" --qt="$qt" \
  --build_tests=n --build_tools=n --build_demo=n --build_markdown_demo=n --build_ribbon_demo=n
xmake -j4
./build/linux/x86_64/"$mode"/pano-reader --version
```

### Windows

在 PowerShell 采用实际安装的 MSVC Qt SDK。JKQT 脚本使用 Ninja 或 NMake，默认生成
`RelWithDebInfo` 名称的两个静态库。MD4C 脚本以 `cl.exe /MD` 构建 Release 静态库。

```powershell
$qt = 'C:\Qt\6.12.0\msvc2022_64'
powershell -ExecutionPolicy Bypass -File scripts\fetch-saribbon-windows.ps1 -QtDir $qt -Mode Release
powershell -ExecutionPolicy Bypass -File scripts\fetch-md4c-windows.ps1
powershell -ExecutionPolicy Bypass -File scripts\fetch-jkqt-windows.ps1 -QtDir $qt
xmake f -c -p windows -a x64 -m release --qt="$qt" `
  --build_tests=n --build_tools=n --build_demo=n --build_markdown_demo=n --build_ribbon_demo=n
xmake -j4
xmake run pano-reader --version
```

正式可执行文件位于 `build\windows\x64\release\pano-reader.exe`。通过 xmake 从源码树
运行时会使用配置的 Qt SDK。Windows Debug 使用 `-m debug` 和 `-Mode Debug`，并需
准备与 `/MDd` 一致的 MD4C、JKQT 和 Qt Debug 库。自备库名与默认名称不同时，可通过
`JKQT_MATHTEXT_LIB`、`JKQT_COMMON_LIB` 指定。

### 自备依赖

可用 `PANO_QT_PREFIX` 指定 Qt SDK，优先使用显式 `--qt`。默认安装位置及覆盖变量如下。

| 依赖 | 默认位置 | 覆盖 |
| --- | --- | --- |
| SARibbon | `build/deps/saribbon/<平台>-<架构>-<模式>/install` | `SARIBBON_ROOT` |
| JKQT | `build/deps/jkqt/usr` | `JKQT_ROOT` |
| MD4C | Linux 系统库，Windows 为 `build/deps/md4c/usr` | `MD4C_ROOT` 指向含 `include` 和 `lib` 的前缀 |

自编 SARibbon 沿用依赖脚本的静态配置，关闭 QWindowKit。SDK 或编译器变更后可用
Linux 的 `--rebuild` 或 Windows 的 `-Force` 重建匹配前缀。Windows 自备 JKQT 可通过
`-Prefix` 切换安装位置，来源和重新构建方式见[对应源码说明](SOURCE_CODE.md)。

## 独立配置与可选目标

源码运行可用 `pano-reader [书库目录]` 显式打开目录。测试或本机诊断使用独立配置，
别把临时书库放进真实书库。正式二进制查找同目录布局的手册，源码树中可直接阅读
[手册首页](user/README.md)。

```bash
sandbox=$(mktemp -d)
PANO_CONFIG_DIR="$sandbox/config" XDG_CONFIG_HOME="$sandbox/qt" \
  ./build/linux/x86_64/release/pano-reader
```

Windows 可在 PowerShell 设 `$env:PANO_CONFIG_DIR` 到新建临时目录；应用文件由该变量隔离，
Qt 自有设置仍按系统用户配置存放。需要完全隔离桌面设置时使用临时系统账户或测试机。

| xmake 配置 | 目标 |
| --- | --- |
| `--build_tests=y` | [现有功能探针](../tests/xmake.lua)。书库和归档选 library、exchange；标注与笔记按影响选 coordinate、text-geometry、interaction、phase1、phase2、note、report、theme。 |
| `--build_tools=y` | `pano-open-timing`、`pano-pdf-timing`，用于打开、渲染、书库或归档的性能诊断。 |
| `--build_demo=y` | 历史 PDF Demo，例如 `pano-demo-reader`。 |
| `--build_markdown_demo=y` | [Markdown Demo](../demo/markdown/README.md)，`pano-markdown-demo`。 |
| `--build_ribbon_demo=y` | [Ribbon Demo](../demo/ribbon/README.md)，`pano-ribbon-demo`，使用同一静态 SARibbon。 |

在根目录用 `xmake f -c` 配置所需选项、Qt 前缀和构建模式，再执行 `xmake -j4` 或
`xmake build -j4 <目标>`。模块定义放在 `src/buildcfg/`，局部 Demo 的 xmake 文件由根工程包含。
以下是启用测试后运行现有离屏探针的例子，需获准执行。部分界面探针默认产生截图，如只需功能
验证可设置 `PANO_PROBE_NO_SCREENSHOTS=1`。

```bash
sandbox=$(mktemp -d)
PANO_CONFIG_DIR="$sandbox/config" XDG_CONFIG_HOME="$sandbox/qt" \
  QT_QPA_PLATFORM=offscreen PANO_PROBE_NO_SCREENSHOTS=1 \
  ./build/linux/x86_64/debug/pano-exchange-probe
```

启用工具后，打开诊断以只读 PDF 和临时书库运行。目标页以 0 为起点，指定的输出文件须尚未
存在。可用 `--scenario reader|library|exchange` 选择工作负载，`--help` 查看超时等参数。
批量脚本需要 Python 3.9 以上，会创建独立测量目录。离屏首绘时间不能推算桌面帧率。
用 `PANO_OPEN_TIMING=1` 可开启正式程序的文本打开日志。

```bash
mkdir -p build/performance
./build/linux/x86_64/release/pano-open-timing /path/to/book.pdf \
  --target 5 --runs 3 --steps 120 --timeout-ms 20000 --output build/performance/book.json
./build/linux/x86_64/release/pano-pdf-timing /path/to/book.pdf
python3 tools/run_performance.py build/linux/x86_64/release/pano-open-timing
```

## 版本、规范与开发记录

软件版本维护于 [VERSION](../VERSION)。数据格式由 [Version.cpp](../src/common/Version.cpp)
统一声明，只有兼容契约变更时才考虑调整。参阅[版本兼容性](specification/version-compatibility.md)、
[书库文件](specification/phase1-data-formats.md)和[数据交换格式](specification/data-exchange-formats.md)。

[开发计划](development)与[实施记录](development/log)保存历史决策、演进和截图。其中
[性能诊断说明](development/log/phase4.2.1-results.md)记录测量口径，
[版本维护实施记录](development/log/phase4.3.2.1-results.md)记录正式兼容基线的验证。
当前维护约定见 [AGENTS.md](../AGENTS.md)，运行包范围见[发布说明](release.md)。
