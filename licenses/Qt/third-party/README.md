# Qt 第三方许可原文

此目录保存从上游固定源码取得的许可与归属文件，供组装运行包时按实际组件选择。
Qt LGPLv3 和 GPLv3 原文见 [许可材料索引](../../README.md)。

- Qt Base 来源与本机 6.12.0 Linux SDK 的 SBOM 一致。Base 的 JPEG 许可对应 `qjpeg`
  插件中的 3.2.0，Qt PDF 中的 JPEG 另有其随附原文。Qt 自带的 MD4C 0.5.3 与 PANO
  链接的 MD4C 0.6.0 也分别记录。
- Qt PDF 的源文件来自 [Qt WebEngine v6.140.0 标签](https://github.com/qt/qtwebengine/tree/v6.140.0)
  指定的 [Chromium 源码快照](https://github.com/qt/qtwebengine-chromium/tree/e2b413ea3e2dc3c533335e12297abfda95b26cfa)。
  PDFium、Abseil、fast_float、FreeType、ICU、libjpeg-turbo、libpng 和 zlib 的许可文字与
  本机 [Qt PDF 构建 SPDX 清单](../reference/linux-x86_64/qtwebengine-chromium-pdf-6.140.0.spdx)
  一致（忽略空白差异）。AGG 和 Little CMS 也有独立上游原文，是否随包以实际 Qt PDF
  构建为准。Windows 及其他 Qt 构建应使用其 SDK 的相应清单。
- `shared/libpng-1.6.58-LICENSE` 已核对 Qt Base 与 Qt PDF 源码中的文件，字节一致。
  `icu-73.2` 对应参考 Qt Linux SDK 的独立 ICU 动态库，Qt PDF 内嵌 ICU 74.2 单独列出。
- 这份目录覆盖已定位的上游原文。最终包按实际 DLL、SO 和插件补充特定构建的完整归属
  文件及对应源码。SDK 的构建参考清单只在与实际候选构建匹配时作为该包的清单使用。

## Qt Base 6.12.0

| 原文 | 上游文件 |
| --- | --- |
| [pcre2-LICENCE.md](base-6.12.0/pcre2-LICENCE.md) | [qt/qtbase](https://github.com/qt/qtbase/blob/025bdad181de241e81bf853c8a2d7bf3d19261a9/src/3rdparty/pcre2/LICENCE.md) |
| [PCRE2-LICENSE-SLJIT](base-6.12.0/PCRE2-LICENSE-SLJIT) | [qt/qtbase](https://github.com/qt/qtbase/blob/025bdad181de241e81bf853c8a2d7bf3d19261a9/src/3rdparty/pcre2/LICENSE-SLJIT) |
| [harfbuzz-COPYING](base-6.12.0/harfbuzz-COPYING) | [qt/qtbase](https://github.com/qt/qtbase/blob/025bdad181de241e81bf853c8a2d7bf3d19261a9/src/3rdparty/harfbuzz-ng/COPYING) |
| [md4c-LICENSE.md](base-6.12.0/md4c-LICENSE.md) | [qt/qtbase](https://github.com/qt/qtbase/blob/025bdad181de241e81bf853c8a2d7bf3d19261a9/src/3rdparty/md4c/LICENSE.md) |
| [libjpeg-LICENSE](base-6.12.0/libjpeg-LICENSE) | [qt/qtbase](https://github.com/qt/qtbase/blob/025bdad181de241e81bf853c8a2d7bf3d19261a9/src/3rdparty/libjpeg/LICENSE) |
| [libjpeg-ijg-license.txt](base-6.12.0/libjpeg-ijg-license.txt) | [qt/qtbase](https://github.com/qt/qtbase/blob/025bdad181de241e81bf853c8a2d7bf3d19261a9/src/3rdparty/libjpeg/ijg-license.txt) |
| [libjpeg-COPYRIGHT.txt](base-6.12.0/libjpeg-COPYRIGHT.txt) | [qt/qtbase](https://github.com/qt/qtbase/blob/025bdad181de241e81bf853c8a2d7bf3d19261a9/src/3rdparty/libjpeg/COPYRIGHT.txt) |
| [Unicode-3.0.txt](base-6.12.0/Unicode-3.0.txt) | [qt/qtbase](https://github.com/qt/qtbase/blob/025bdad181de241e81bf853c8a2d7bf3d19261a9/LICENSES/Unicode-3.0.txt) |
| [Unicode-attribution.txt](base-6.12.0/Unicode-attribution.txt) | [qt/qtbase](https://github.com/qt/qtbase/blob/025bdad181de241e81bf853c8a2d7bf3d19261a9/src/corelib/text/qt_attribution.json) |
| [publicsuffix-LICENSE](base-6.12.0/publicsuffix-LICENSE) | [publicsuffix/list](https://github.com/publicsuffix/list/blob/e452c7058d6946bd76952b128c12f5ce87a5acb8/LICENSE) |
| [libpsl-COPYING](base-6.12.0/libpsl-COPYING) | [rockdaboot/libpsl](https://github.com/rockdaboot/libpsl/blob/664f3dc85259ec65e30248a61fa1c45b7b0e4c3f/COPYING) |
| [double-conversion-LICENSE](base-6.12.0/double-conversion-LICENSE) | [google/double-conversion](https://github.com/google/double-conversion/blob/v3.4.0/LICENSE) |
| [tinycbor-LICENSE](base-6.12.0/tinycbor-LICENSE) | [intel/tinycbor](https://github.com/intel/tinycbor/blob/v7.0/LICENSE) |
| [VulkanMemoryAllocator-LICENSE.txt](base-6.12.0/VulkanMemoryAllocator-LICENSE.txt) | [GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator](https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator/blob/v3.3.0/LICENSE.txt) |
| [emoji-segmenter-LICENSE](base-6.12.0/emoji-segmenter-LICENSE) | [google/emoji-segmenter](https://github.com/google/emoji-segmenter/blob/0.4.0/LICENSE) |
| [agl-aglfn-LICENSE.md](base-6.12.0/agl-aglfn-LICENSE.md) | [adobe-type-tools/agl-aglfn](https://github.com/adobe-type-tools/agl-aglfn/blob/0276763a3cdf204a1badc283d90f5bc7ac13130d/LICENSE.md) |
| [DirectX-Graphics-Samples-LICENSE](base-6.12.0/DirectX-Graphics-Samples-LICENSE) | [microsoft/DirectX-Graphics-Samples](https://github.com/microsoft/DirectX-Graphics-Samples/blob/0aa79bad78992da0b6a8279ddb9002c1753cb849/LICENSE) |
| [ICC-License.txt](base-6.12.0/ICC-License.txt) | [qt/qtbase](https://github.com/qt/qtbase/blob/025bdad181de241e81bf853c8a2d7bf3d19261a9/LICENSES/LicenseRef-ICC-License.txt) |
| [Imlib2.txt](base-6.12.0/Imlib2.txt) | [qt/qtbase](https://github.com/qt/qtbase/blob/025bdad181de241e81bf853c8a2d7bf3d19261a9/LICENSES/Imlib2.txt) |
| [FTL.txt](base-6.12.0/FTL.txt) | [qt/qtbase](https://github.com/qt/qtbase/blob/025bdad181de241e81bf853c8a2d7bf3d19261a9/LICENSES/FTL.txt) |

## Qt PDF 6.140.0

| 原文 | 上游文件 |
| --- | --- |
| [PDFium-LICENSE](pdf-6.140.0/PDFium-LICENSE) | [qt/qtwebengine-chromium](https://github.com/qt/qtwebengine-chromium/blob/e2b413ea3e2dc3c533335e12297abfda95b26cfa/chromium/third_party/pdfium/LICENSE) |
| [Chromium-LICENSE](pdf-6.140.0/Chromium-LICENSE) | [qt/qtwebengine-chromium](https://github.com/qt/qtwebengine-chromium/blob/e2b413ea3e2dc3c533335e12297abfda95b26cfa/chromium/LICENSE) |
| [Abseil-LICENSE](pdf-6.140.0/Abseil-LICENSE) | [qt/qtwebengine-chromium](https://github.com/qt/qtwebengine-chromium/blob/e2b413ea3e2dc3c533335e12297abfda95b26cfa/chromium/third_party/abseil-cpp/LICENSE) |
| [fast_float-LICENSE-MIT](pdf-6.140.0/fast_float-LICENSE-MIT) | [qt/qtwebengine-chromium](https://github.com/qt/qtwebengine-chromium/blob/e2b413ea3e2dc3c533335e12297abfda95b26cfa/chromium/third_party/fast_float/src/LICENSE-MIT) |
| [FreeType-FTL.TXT](pdf-6.140.0/FreeType-FTL.TXT) | [qt/qtwebengine-chromium](https://github.com/qt/qtwebengine-chromium/blob/e2b413ea3e2dc3c533335e12297abfda95b26cfa/chromium/third_party/freetype/src/docs/FTL.TXT) |
| [ICU-74.2-LICENSE](pdf-6.140.0/ICU-74.2-LICENSE) | [qt/qtwebengine-chromium](https://github.com/qt/qtwebengine-chromium/blob/e2b413ea3e2dc3c533335e12297abfda95b26cfa/chromium/third_party/icu/LICENSE) |
| [libjpeg-turbo-LICENSE.md](pdf-6.140.0/libjpeg-turbo-LICENSE.md) | [qt/qtwebengine-chromium](https://github.com/qt/qtwebengine-chromium/blob/e2b413ea3e2dc3c533335e12297abfda95b26cfa/chromium/third_party/libjpeg_turbo/LICENSE.md) |
| [libjpeg-turbo-README.ijg](pdf-6.140.0/libjpeg-turbo-README.ijg) | [qt/qtwebengine-chromium](https://github.com/qt/qtwebengine-chromium/blob/e2b413ea3e2dc3c533335e12297abfda95b26cfa/chromium/third_party/libjpeg_turbo/README.ijg) |
| [zlib-LICENSE](pdf-6.140.0/zlib-LICENSE) | [qt/qtwebengine-chromium](https://github.com/qt/qtwebengine-chromium/blob/e2b413ea3e2dc3c533335e12297abfda95b26cfa/chromium/third_party/zlib/LICENSE) |
| [Little-CMS-LICENSE](pdf-6.140.0/Little-CMS-LICENSE) | [qt/qtwebengine-chromium](https://github.com/qt/qtwebengine-chromium/blob/e2b413ea3e2dc3c533335e12297abfda95b26cfa/chromium/third_party/pdfium/third_party/lcms/LICENSE) |
| [Anti-Grain-Geometry-copying](pdf-6.140.0/Anti-Grain-Geometry-copying) | [qt/qtwebengine-chromium](https://github.com/qt/qtwebengine-chromium/blob/e2b413ea3e2dc3c533335e12297abfda95b26cfa/chromium/third_party/pdfium/third_party/agg23/copying) |

## 其他已确认来源

| 原文 | 上游文件 |
| --- | --- |
| [shared/libpng-1.6.58-LICENSE](shared/libpng-1.6.58-LICENSE) | [qt/qtbase](https://github.com/qt/qtbase/blob/025bdad181de241e81bf853c8a2d7bf3d19261a9/src/3rdparty/libpng/LICENSE) |
| [icu-73.2/LICENSE](icu-73.2/LICENSE) | [unicode-org/icu](https://github.com/unicode-org/icu/blob/release-73-2/icu4c/LICENSE) |
