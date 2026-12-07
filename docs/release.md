# PANO 运行包规范

首版计划从对应平台的正式 Release 产物分别生成 Windows x64 和 Linux x86_64 ZIP。
两端各有一个运行包，脚本与运行时部署在下一阶段实现。

## 输入与产物

- 在对应平台按照[构建指南](build.md)编译正式目标，关闭测试、性能工具与三个 Demo。
  使用仓库根 [VERSION](../VERSION) 确定包名。核对该值与二进制 `--version`，以及架构、
  构建模式和已选用的运行依赖。
- Windows 输出 `PANO-<version>-windows-x64.zip`，Linux 输出
  `PANO-<version>-linux-x86_64.zip`。分别与单一顶层目录同名，去掉末尾 `.zip`。
  计划输出到 `dist/`，并为每个 ZIP 生成 SHA-256 校验文件。
- 对应源码及需要的重建或重新链接材料可作为独立交付物。每个包内记录适用材料的实际地址与
  校验信息，见[对应源码说明](SOURCE_CODE.md)。

## 运行包目录与收集方式

```text
PANO-<version>-<platform>-<arch>/
    pano-reader.exe            Windows 入口；Linux 使用相应可执行文件或启动入口
    <runtime files>            该平台运行所需的可再分发依赖
    README.txt
    VERSION
    CHANGELOG.md
    LICENSE
    docs/
        user/
        images/                有实际引用时收集
        specification/
        THIRD_PARTY_NOTICES.md
        SOURCE_CODE.md
    licenses/
        README.md
        <component materials>
    resources/
        branding/
            pano-logo.svg
            pano-icon.svg
```

| 内容 | 来源和要求 |
| --- | --- |
| 可执行程序、运行库、平台插件 | 只收集目标平台正式程序和实际需要且可再分发的文件。以二进制依赖、独立环境启动和插件加载结果确认。 |
| `README.txt` | 以 [启动说明模板](release-readme.txt) 为起点，填写实际验证的平台条件、宿主依赖和启动方式，去掉占位符。 |
| 用户文档 | 复制 `docs/user/` 下的当前 Markdown、其实际引用的 `docs/images/` 文件，以及现行三份规范 `version-compatibility.md`、`phase1-data-formats.md`、`data-exchange-formats.md`。保留相对目录。 |
| 品牌资源 | 保留手册引用的完整 Logo，另提供独立 SVG 图标供 Linux 桌面集成使用。程序中嵌入的图标和 Windows ICO 已在二进制内，运行包无需重复放置 ICO 或命令图标。 |
| 开源材料 | 复制根 `LICENSE`、[第三方组件与许可](THIRD_PARTY_NOTICES.md)、[对应源码说明](SOURCE_CODE.md) 和 `licenses/README.md`。按[许可索引](../licenses/README.md)将原文复制到指定包内位置，收集实际 Qt SDK 模块／插件及平台库的通知与源码信息。 |
| 版本与发布记录 | 复制根 `VERSION`、`CHANGELOG.md`，与实际二进制和发布状态一致。 |

保持用户手册中所有相对链接可离线打开。帮助入口以正式可执行文件所在目录为根，优先查找
`docs/user/index.html`，其次 `docs/user/README.md`。当前只有 Markdown 维护源，若后续
增加离线 HTML，可从该源生成并验证完整相对引用。开源许可入口先打开
`docs/THIRD_PARTY_NOTICES.md`，也可使用同目录布局的根 `LICENSE`。

组装 `licenses/Qt/third-party/` 时按实际 Qt SDK 模块和插件选取对应的许可及版权声明，
并按包内文件生成 `README.md`。仓库的上游原文和 SDK 参考清单用于比对来源，运行包的
清单使用对应二进制的构建记录。

仅按文件清单向全新的暂存目录复制。运行包排除开发文档、历史截图、测试探针、性能工具、
Demo、示例 PDF、Git 和 xmake 元数据、编译中间文件、开发头文件、静态链接库、调试符号，
以及本机配置、书库、测试数据、日志与缓存。所需的重建或重新链接材料随对应源码交付。
真实界面截图由用户提供后只收集实际引用的代表场景。

## 平台条件

- **Windows x64** · 需要匹配 SDK 的 Qt DLL 和必要插件，以及合法可再分发的 MSVC
  运行时方案。部署后在没有 Qt SDK、xmake 和 MSVC 开发环境的系统上验证解压启动，
  确认实际 Windows 最低版本、插件和任务栏图标。
- **Linux x86_64** · 以实际验收的 Arch Linux x86_64 桌面环境为参考。检查可执行权限、
  ELF 链接器及 ABI、Qt 插件、宿主依赖、空间与中文路径、用户替换兼容库的方式，以及脱离
  开发机器路径后的启动。保留宿主 glibc、系统图形驱动等底层组件，按实际部署说明需要
  的系统版本和包。验证过的发行版和桌面预设以随包说明为准。

使用系统本机配置目录及用户选定的书库。程序目录可替换，真实书库和配置均不纳入 ZIP。

## 下一阶段的本地打包入口

计划使用单个 Python 入口 `scripts/release.py`，从已完成的本机 Release 构建开始。
自动识别当前平台及统一版本，允许在确有需要时指向指定产物目录。Git 分支、Tag、清洁状态、
无 Git、完整测试和性能记录都不作为本地打包条件。

必要输入缺失、二进制版本不一致或复制、压缩失败时，应明确指出问题并退出。选择明确的
旧包保留或替换规则，成功前不要发布半成品。正式对外分发还需核对实际对应源码、可重新
链接或替换库的材料、许可及权利、干净机器启动和主要工作流。这些验收独立于本地生成 ZIP。
