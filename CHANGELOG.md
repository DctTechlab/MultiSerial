# 更新记录 · Changelog

## 未发布 · Unreleased

- 每通道接收监视上限从 3,000 行提高到 10,000 行，保留原有字符数限制。更新了中英文界面截图和 MCP 设置指南。
- Raised the monitor limit from 3,000 to 10,000 lines per channel while keeping the existing character cap. Updated the screenshots and MCP setup guide.

- 新增可选的 MCP 局域网只读诊断。通过 HTTP 在可信局域网共享指定通道，支持跨通道检索、异常筛选、同步标签与时间窗口查询。每次共享默认启用访问认证，可手动关闭。
- Added opt-in, read-only MCP diagnostics over HTTP for selected channels on a trusted subnet, including log search, issue filtering, synchronized markers and event context. Token authentication defaults to on and can be disabled per session.

## 1.0.0.1

- “带备注打标签…”从“更多”移到了顶部“打标签”按钮右侧的下拉菜单。
- 点击主按钮或按 **Ctrl+M** 可给所有已连接通道同步打标签。按 **Ctrl+Shift+M** 可先输入备注。两个快捷键在全屏下都可用。
- 更新了中英文使用说明和界面截图。

- “Mark logs with a note…” moved from More to the dropdown next to **Mark logs**.
- Click **Mark logs** or press **Ctrl+M** to mark all connected channels at once. Press **Ctrl+Shift+M** to add a note. Both shortcuts work in full screen.
- Updated the Chinese and English guides and screenshots.

## 1.0.0.0

首个公开源码版本，面向 Windows x64。

- 多串口独立收发、临时别名、连接状态与断开告警。
- 跨通道同步标签、UTF-8 与 HEX 监视、关键词查找和多词筛选。
- 原始字节录制、持续文本日志和当前视图导出。
- 定长与分隔符拆包、CRC16/Modbus、SUM8、XOR8、逐帧预览和选区建字段。
- 中文与英文界面、深浅主题、三路模拟演示和 Windows 自动测试。
- “关于”提供 Qt 版权、离线许可证、双语第三方声明和按组件下载源码的入口。
- Windows 构建附带 `SOURCES.md`，包含校验值和替换步骤。提供 Qt 源码下载校验工具。

Initial source release for Windows x64. Includes parallel serial channels, synchronized markers, filtered logs, raw capture, frame inspection, a bilingual interface and a three-channel demo.

The About dialog includes Qt notices, offline licenses, localized third-party notices and per-component source downloads. Windows builds include checksums and replacement steps in `SOURCES.md`. A tool verifies Qt source downloads.
