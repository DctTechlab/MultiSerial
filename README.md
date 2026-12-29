# <img src="src/ui/assets/app-64.png" width="36" alt=""> MultiSerial

中文 · [English](README_EN.md)　|　[使用手册](docs/user-guide.md) · [参与开发](CONTRIBUTING.md) · [更新记录](CHANGELOG.md)

[![下载 Windows 安装版](docs/images/download-windows.svg)](https://github.com/usejuyotemu82-boop/MultiSerial/releases/latest/download/MultiSerial-win64-Setup.exe)

**MultiSerial V1.0.0.1** · Windows x64 · 已包含 Qt 运行库。下载后双击安装，从开始菜单打开 MultiSerial。[更新说明、校验值与对应源码](https://github.com/usejuyotemu82-boop/MultiSerial/releases/latest)

MultiSerial 是用 C++17 和 Qt 6 开发的多串口调试工具。你可以同时监看多台设备，在同一时刻给各路日志打标签，再从日志定位到需要分析的报文。每个串口有独立的收发线程、拆包规则和录制文件。

![三路模拟串口与接收监视，顶部工具栏中“打标签”右侧为 MCP 诊断](docs/images/monitor.png)

截图来自 `main` 分支的开发版。上方安装包尚未包含 [MCP 诊断](docs/mcp.md)，可按下方步骤从源码构建体验。

## 从源码构建与试用演示

如果要自行编译，请在 Windows x64 上安装 Visual Studio 2022 或 Build Tools 的“使用 C++ 的桌面开发”工作负载、CMake 3.21+ 和 Qt 6.8.3 MSVC 2022 64 位套件，包含 Widgets、Network、SerialPort 和 Test。

在 PowerShell 7 里执行下面的命令，将 Qt 路径改为自己的安装目录。

```powershell
git clone https://github.com/usejuyotemu82-boop/MultiSerial.git
cd MultiSerial
.\build.ps1 -QtRoot 'C:\Qt\6.8.3\msvc2022_64'
.\dist\MultiSerialQt.exe --demo
```

演示会生成三路模拟数据，无需接设备。按 **Ctrl+M** 快速打标签，或按 **Ctrl+Shift+M** 添加带备注的标签。再用 **Ctrl+1**、**Ctrl+2** 切换通道，按 **Ctrl+F** 搜索 `MARK`，就能找到同一时刻的位置。

连接真实设备时，关闭演示并双击 `启动工具.cmd`。点击“添加并配置通道”，选择端口和波特率，再点“连接串口”。程序启动时不会自动连接，端口别名仅在本次运行有效。

## 局域网 AI 诊断

在开发版顶部工具栏点击“打标签”右侧的 **MCP 诊断**，可向同网段的 MCP 客户端只读共享指定通道。可跨通道检索日志、查找异常和同步标签、对照事件前后文。服务默认关闭，开启共享时默认需要令牌，可仅对本次共享关闭访问认证。HTTP 明文传输令牌和日志，仅限可信局域网使用。参见[连接与权限说明](docs/mcp.md)。

## 常用操作

| 想做什么 | 操作 |
| --- | --- |
| 区分相同型号的设备 | 选中通道按 F2，设置“主控板”“传感器”等别名 |
| 定位异常并查看上下文 | Ctrl+F 查找，F3 / Shift+F3 跳转。勾选“只看匹配行”，输入 `timeout,error` 可保留包含任一词的行 |
| 看中英文日志或原始字节 | 切换 UTF-8 / HEX。F11 全屏查看当前通道，其他通道继续接收 |
| 留存现场数据 | “保存日志”导出当前保留的文本，“录制”持续写入原始接收字节 |
| 检查协议字段 | 按分隔符或定长拆包，选择 CRC16/Modbus、SUM8 或 XOR8 校验，在“帧解析”中选中字节建字段 |

![演示模式下查看接收时间、帧间隔和字节](docs/images/protocol.png)

**试一帧数据**　收到 `01 03 00 00 00 0A C5 CD` 时，设为 8 字节定长、CRC16/Modbus 校验。以第一个字节为偏移 0，从偏移 4 读取 `UInt16 BE`，结果是 10。这里提供的是 CRC 校验，完整 Modbus RTU 协议栈不在本版范围内。

开发版每个通道最多显示最近 10,000 行，长日志还受约 200 万字符的限制。需要长时间保留记录时，请开启“持续日志”。更多示例和快捷键见[使用手册](docs/user-guide.md)。

## 许可

© MultiCOMLab。项目原创代码按 [GPL-3.0-only](LICENSE) 发布。Qt 等第三方组件适用各自的许可证，详见[第三方声明](THIRD_PARTY_NOTICES.md)和[许可文件](licenses/README.md)。

打开“更多 → 关于”，可以下载应用和 Qt 源码，离线阅读 GPL、LGPL 和第三方声明。官方 Windows 构建动态链接 Qt 6.8.3，允许替换兼容的 Qt 库。校验值、构建说明链接和替换步骤见程序旁的 `SOURCES.md`。分发程序前请阅读[发布检查清单](docs/distribution.md)。
