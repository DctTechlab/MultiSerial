# 更新记录 · Changelog

## 1.0.0.3

- “关于”窗口、安装程序和使用文档中的链接已更新，直接指向 [DctTechlab/MultiSerial](https://github.com/DctTechlab/MultiSerial)。构建和自动发布配置也已同步更新。
- 串口收发、日志和 MCP 诊断功能保持不变。

- Links in the About dialog, installer and documentation now point directly to [DctTechlab/MultiSerial](https://github.com/DctTechlab/MultiSerial). The build and release workflows use the new repository address as well.
- Serial communication, logging and MCP diagnostics are unchanged.

## 1.0.0.2

- 点击顶部工具栏的 **MCP 诊断**，可让 AI 客户端只读查询所选串口的日志，跨通道对照时间、同步标签和异常前后文。[查看连接指南](https://github.com/DctTechlab/MultiSerial/blob/v1.0.0.2/docs/mcp.md)
- 共享默认关闭，每次开启时默认要求访问令牌。可为本次共享关闭认证。HTTP 明文传输日志和令牌，请仅在可信网络中使用。
- 每通道接收监视上限从 3,000 行提高到 10,000 行，仍受约 200 万字符的限制。MCP 诊断缓存独立保留每通道最近 3,000 条记录，另有字符数限制。
- 调整了帧解析表格的列宽，英文校验结果可完整显示。更新了中英文界面截图。

- Select **MCP diagnostics** in the toolbar to give an AI client read-only access to selected serial logs. Compare timestamps and shared markers across channels and inspect events around an error.
- Sharing is off by default. Each session requires a token unless you disable authentication for that session. Use a trusted network because HTTP sends logs and tokens in plain text.
- The monitor now keeps up to 10,000 lines per channel, up from 3,000, with the existing cap of about two million characters. The separate MCP buffer holds up to 3,000 events per channel and has its own character limit.
- Adjusted the Frame Inspector columns to show English check results in full. Updated screenshots in both languages.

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
