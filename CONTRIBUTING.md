# 参与开发 · Contributing

欢迎使用中文或英文提交 Issue 和 Pull Request。请先搜索相似问题，再提供最小复现步骤。不要贴出客户日志、设备序列号、凭据或内部地址。尽量使用 `--demo` 或自造报文。

Please report problems in Chinese or English with a minimal example, your Windows and Qt versions, and expected versus actual behavior. Use synthetic traffic. Remove identifiers, addresses, secrets and customer data from logs and screenshots.

## 本地检查 · Local checks

按 [README](README.md) 安装 Windows x64 开发环境。在 PowerShell 7 设置 Qt 安装路径后运行以下命令。

```powershell
$env:QT_ROOT_DIR = 'C:\Qt\6.8.3\msvc2022_64'
.\build.ps1 -Configuration Release
.\dist\MultiSerialQt.exe --demo
```

The script accepts `-QtRoot`, then checks `QT_ROOT_DIR`, then defaults to the path above. It builds into `build`, runs CTest and deploys to `dist`. Run `--demo --language en` for the English UI. Use a separate output directory for experiments with `-OutputDirectory`.

完成编译后可以单独运行测试。请确保 CMake 的 bin 目录在 PATH 中。

```powershell
$env:PATH = "$env:QT_ROOT_DIR\bin;$env:PATH"
ctest --test-dir build -C Release --output-on-failure
```

默认测试覆盖串口核心、字段解码、界面生命周期、日志导出和文本流。可选集成测试会打开 `CNCA0` 和 `CNCB0`，仅在这两个端口是空闲的 com0com 虚拟串口对时设置 `MS_TEST_COM0COM=1`。DTR/DSR 用例要求对端 DTR 接本端 DSR。

Only set `MS_TEST_COM0COM=1` for a dedicated idle com0com pair named `CNCA0` and `CNCB0`. The hardware handshake test expects crossed DTR/DSR lines.

## 提交前 · Before a pull request

- 每次聚焦一个问题。修复缺陷时补充回归测试，界面改动请检查中英文、深浅主题和窄窗口。
- 串口线程、拆包和字段解析位于 `src/core`，通道和主窗口位于 `src`，日志与主题位于 `src/ui`。修改交互前可阅读[界面说明](docs/UI_DESIGN.md)。
- 修改版本时同步更新 `CMakeLists.txt` 的项目版本、中文 README 中唯一的版本号和更新记录。
- Keep changes focused, include regression tests and report any skipped checks. Test UI changes in both languages and themes. Submit only material you can contribute under [GPL-3.0-only](LICENSE). Document third-party sources and terms separately.
