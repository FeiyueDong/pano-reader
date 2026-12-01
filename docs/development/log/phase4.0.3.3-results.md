# Phase 4.0.3.3 实施记录

## 批次 A

- 区域高亮独立于框选。拖动创建、浮动操作和右键使用同一预设，预设颜色在绘制时作为填充色，标注仍按矩形保存。直接文本标注与选区菜单使用目标工具预设。
- 便签沿用 NotePoint 和现有草稿。截图笔记采用同页选区渲染，限制整页中间图像尺寸，再选择新建、当前或指定笔记。编辑器截图绑定发起的会话与笔记 ID，支持干净草稿。区域图片保存和复制共用选区图像。
- 正式阅读数据仍使用 schema 3。构建使用 Arch Linux x86_64、Qt 6.12.0 和已有 SARibbon v2.9.8。执行 `xmake f -c -m debug --qt="$qt" --build_tests=y` 与 `xmake -j4`，其中 `qt` 为本机 GCC SDK 前缀。
- 在独立临时书库和配置下执行六个离屏探针，`pano-interaction-probe`、`pano-phase1-probe`、`pano-phase2-probe`、`pano-note-probe`、`pano-report-probe`、`pano-theme-probe` 均通过。补充检查了区域高亮填充一致性、截图取消工具恢复和干净草稿接收截图。
