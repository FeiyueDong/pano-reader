# 许可材料索引

PANO 原创代码见 [MIT 原文](../LICENSE)。组件、版本和使用范围见
[第三方组件与许可](../docs/THIRD_PARTY_NOTICES.md)，对应源码见[源码说明](../docs/SOURCE_CODE.md)。

下表给出原文在源码树中的来源及运行包内的位置。源码树已有单一原文的组件，构建运行包时
按表实际复制该文件。运行包中的许可可与网络断开时直接查阅。

| 组件 | 源码树来源 | 运行包中相对 `licenses/` 的位置 |
| --- | --- | --- |
| SARibbon／SAColorWidgets | `demo/ribbon/LICENSE-SARibbon`，固定 SARibbon 提交的根 LICENSE | `SARibbon/LICENSE` |
| MD4C／md4c-html | [v0.6.0 LICENSE.md](MD4C/LICENSE.md) | `MD4C/LICENSE.md` |
| JKQTCommon／JKQTMathText | [LGPL 2.1 原文](JKQtPlotter/LICENSE) | `JKQtPlotter/LICENSE` |
| XITS／Fira Math | [XITS OFL 原文](JKQtPlotter/XITS-OFL.txt)、[Fira Math 原文](JKQtPlotter/FiraMath-LICENSE)，取自 Windows 默认固定源码，与本机 Linux 包安装件一致 | `JKQtPlotter/XITS-OFL.txt`、`JKQtPlotter/FiraMath-LICENSE` |
| Qt LGPLv3 | [LGPLv3 原文](Qt/LGPL-3.0-only.txt)、[GPLv3 原文](Qt/GPL-3.0-only.txt)，取自参考 Qt Base 提交的 `LICENSES/` | `Qt/LGPL-3.0-only.txt`、`Qt/GPL-3.0-only.txt` |
| Qt Base、SVG、PDF 和插件的第三方归属 | 实际 Qt SDK 的 `sbom/`、对应源码 `LICENSES/`、第三方归属清单及实际随包组件的原文。Qt PDF 还需其对应 PDFium／Chromium PDF 归属 | `Qt/third-party/` |
| miniz | `third_party/miniz/LICENSE` | `miniz/LICENSE` |
| Lucide／Feather | `resources/icons/LICENSE-lucide` | `Lucide/LICENSE-lucide` |
| 其他随包运行库 | 按实际库、插件、运行时来源和许可补充 | 各组件独立目录 |

Qt 许可原文保留既定条款。SDK 的 SPDX 文件用于定位模块、版本和内嵌组件，发布时还需保留
对应的完整原文和版权声明。当前的 Qt、运行时及间接依赖清单将在实际部署之后确定。
