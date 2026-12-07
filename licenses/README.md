# 许可材料索引

PANO 原创代码见 [MIT 原文](../LICENSE)。组件、版本和使用范围见
[第三方组件与许可](../docs/THIRD_PARTY_NOTICES.md)，对应源码见[源码说明](../docs/SOURCE_CODE.md)。

下表给出原文在源码树中的来源及运行包内的位置。源码树已有单一原文的组件，构建运行包时
按表实际复制该文件。运行包中的许可可与网络断开时直接查阅。

| 组件 | 源码树来源 | 运行包中相对 `licenses/` 的位置 |
| --- | --- | --- |
| SARibbon／SAColorWidgets | `demo/ribbon/LICENSE-SARibbon`，[SARibbon v2.9.8 原文](https://github.com/czyt1988/SARibbon/blob/26c8e0b22f904c23a0acbefb5b61f3358e1c47bb/LICENSE) | `SARibbon/LICENSE` |
| MD4C／md4c-html | [本地原文](MD4C/LICENSE.md)，[MD4C v0.6.0](https://github.com/mity/md4c/blob/v0.6.0/LICENSE.md) | `MD4C/LICENSE.md` |
| JKQTCommon／JKQTMathText | [LGPL 2.1 原文](JKQtPlotter/LICENSE)，[JKQtPlotter 固定提交](https://github.com/jkriege2/JKQtPlotter/blob/9e9f0af8b140192e3de7ff866a0013e7da5e1e93/LICENSE) | `JKQtPlotter/LICENSE` |
| XITS／Fira Math | [XITS OFL 原文](JKQtPlotter/XITS-OFL.txt)、[Fira Math 原文](JKQtPlotter/FiraMath-LICENSE)，[JKQtPlotter 固定源码中的字体资源](https://github.com/jkriege2/JKQtPlotter/tree/9e9f0af8b140192e3de7ff866a0013e7da5e1e93/lib/jkqtmathtext/resources) | `JKQtPlotter/XITS-OFL.txt`、`JKQtPlotter/FiraMath-LICENSE` |
| Qt LGPLv3 | [LGPLv3 原文](Qt/LGPL-3.0-only.txt)、[GPLv3 原文](Qt/GPL-3.0-only.txt)，与参考 Qt Base、Qt SVG 及 Qt PDF 发布源码的文本一致 | `Qt/LGPL-3.0-only.txt`、`Qt/GPL-3.0-only.txt` |
| Qt Base、SVG、PDF 和插件的第三方归属 | [已归档的上游原文与来源](Qt/third-party/README.md)，另核对实际 Qt SDK 的 `sbom/` 和对应源码 | `Qt/third-party/` |
| miniz | `third_party/miniz/LICENSE`，[miniz 3.1.0 原文](https://github.com/richgel999/miniz/blob/3.1.0/LICENSE) | `miniz/LICENSE` |
| Lucide／Feather | `resources/icons/LICENSE-lucide`，[Lucide 原文](https://github.com/lucide-icons/lucide/blob/e284334dbe0a2d4ec1d6656f829b9c86355b9d8a/LICENSE)，另附 [Feather 原文](Feather/LICENSE) | `Lucide/LICENSE-lucide`、`Feather/LICENSE` |
| 其他随包运行库 | 按实际库、插件、运行时来源和许可补充 | 各组件独立目录 |

最终打包按实际二进制、插件和 Qt SDK 的 SPDX 清单收集相应的许可与版权声明，补齐本索引
尚未覆盖的实际随包项。运行包中的 Qt 第三方索引只列出包内已有文件。
