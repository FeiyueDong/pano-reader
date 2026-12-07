<img src="resources/branding/pano-logo.svg" alt="PANO" width="168">

# PANO

PANO 是一个本地优先的 PDF 阅读、标注和笔记工作台。PDF 原文始终只读，阅读位置、
书签、标注和 Markdown 笔记保存在独立书库中。使用书库无需账号或网络。

- **阅读** · 同时打开多本书，使用单双页、连续布局、目录、缩略图、书签和全文查找。
- **标注** · 高亮文字或区域，绘制箭头、形状和画笔路径，添加便签、文本框、图片和链接。
- **笔记** · 按分组整理 Markdown 笔记，预览公式和图片，从页面摘录并回到原文。可把整书、
  分组或单篇笔记汇成阅读报告。
- **书库** · 管理书架、标签、收藏和阅读状态。可导出单书包、备份整库，并迁移到另一台设备。

## 下载与快速开始

首个公开版本正在准备，版本见 [VERSION](VERSION)。
计划在 [GitHub Releases](https://github.com/FeiyueDong/pano-reader/releases) 提供 Windows x64
和 Linux x86_64 的独立 ZIP。此前版本已有 Windows 实机使用反馈。本轮已验证 Linux 源码
构建，运行包和最终系统要求以发布候选验收为准，Linux 以 Arch Linux x86_64 为参考。

首次使用可按[快速开始](docs/user/getting-started.md)新建书库并导入第一份 PDF。
希望先从源码运行的开发者可查阅[构建指南](docs/build.md)。

## 文档

| 文档 | 内容 |
| --- | --- |
| [用户手册](docs/user/README.md) | 阅读、标注、笔记、书库和软件设置 |
| [备份与迁移](docs/user/data-management.md) | 源文件绑定、书籍包、整库备份和故障处理 |
| [版本与数据兼容性](docs/specification/version-compatibility.md) | 正式数据基线及旧开发数据的处理 |
| [更新记录](CHANGELOG.md) | 首版功能、发布状态和兼容性 |
| [构建指南](docs/build.md) · [发布说明](docs/release.md) | 开发依赖与运行包内容 |
| [第三方组件与许可](docs/THIRD_PARTY_NOTICES.md) | 组件归属、许可原文和对应源码 |

## 使用限制

全文查找和文字摘录依赖 PDF 文本层。扫描件须先由其他工具生成文本层，PANO 不提供 OCR。
页面上的阅读成果保存在书库，PANO 不提供 PDF 编辑或带标注 PDF 导出。跨设备使用可通过
备份恢复或顺序迁移，项目不提供云同步或移动端。

## 许可

PANO 原创代码使用 [MIT](LICENSE)。感谢 SARibbon、MD4C、JKQtPlotter、Qt、miniz、
Lucide 和 Feather 的贡献者。各组件和资源适用各自的许可，详见
[第三方组件与许可](docs/THIRD_PARTY_NOTICES.md)。
