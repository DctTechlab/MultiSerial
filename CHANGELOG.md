# 更新记录 · Changelog

## 未发布 · Unreleased

- “带备注打标签…”移到顶部“打标签”下拉菜单。按 Ctrl+M 快速打标签，按 Ctrl+Shift+M 输入备注。两个快捷键在全屏下都可用。
- Moved “Mark logs with a note…” to the Mark logs dropdown. Ctrl+M adds a quick marker and Ctrl+Shift+M opens the note dialog. Both shortcuts work in full screen.

- 源码页按组件提供下载按钮，校验值和替换步骤保留在 `SOURCES.md`。第三方声明跟随界面语言。
- Added per-component source downloads and localized third-party notices. Checksums and replacement steps remain in `SOURCES.md`.

- “关于”新增 Qt 版权、离线许可证、第三方声明和对应源码入口。
- Windows 构建附带源码说明。提供 Qt 源码下载校验工具。

Added offline license texts and Qt notices, a source manifest for Windows builds and a tool for verifying Qt source downloads.

## 1.0.0.0

首个公开源码版本，面向 Windows x64。

- 多串口独立收发、临时别名、连接状态与断开告警。
- 跨通道同步标签、UTF-8 与 HEX 监视、关键词查找和多词筛选。
- 原始字节录制、持续文本日志和当前视图导出。
- 定长与分隔符拆包、CRC16/Modbus、SUM8、XOR8、逐帧预览和选区建字段。
- 中文与英文界面、深浅主题、三路模拟演示和 Windows 自动测试。

Initial source release for Windows x64. Includes parallel serial channels, synchronized markers, filtered logs, raw capture, frame inspection, a bilingual interface and a three-channel demo.
