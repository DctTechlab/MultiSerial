# <img src="src/ui/assets/app-64.png" width="36" alt=""> MultiSerial

[中文](README.md) · English　|　[Contributing](CONTRIBUTING.md) · [Changelog](CHANGELOG.md)

[![Download for Windows](docs/images/download-windows-en.svg)](https://github.com/usejuyotemu82-boop/MultiSerial/releases/latest/download/MultiSerial-win64-Setup.exe)

The button downloads the latest stable installer for Windows x64. Qt is included. [Release notes, checksum and source code](https://github.com/usejuyotemu82-boop/MultiSerial/releases/latest)

A Windows serial monitor for debugging several devices at once. Each port has its own worker thread, framing rules and recording file. Insert one timestamped marker across connected ports to compare what each device did around the same event.

![Three simulated ports in the receive monitor, with MCP diagnostics next to Mark logs](docs/images/monitor-en.png)

These screenshots show the development build on `main`. The V1.0.0.1 installer does not include MCP diagnostics. Build from source below to try it.

## Build and try the demo

Install the Visual Studio 2022 Desktop development with C++ workload or equivalent Build Tools, CMake 3.21+ and Qt 6.8.3 for MSVC 2022 x64 with Widgets, Network, SerialPort and Test. Run these commands in PowerShell 7, replacing the Qt path with your installation.

```powershell
git clone https://github.com/usejuyotemu82-boop/MultiSerial.git
cd MultiSerial
.\build.ps1 -QtRoot 'C:\Qt\6.8.3\msvc2022_64'
.\dist\MultiSerialQt.exe --demo --language en
```

The demo simulates three ports without opening a physical device. Press **Ctrl+M** to mark an event or **Ctrl+Shift+M** to add a marker with a note. Switch between ports with **Ctrl+1** and **Ctrl+2**, then search for `MARK` with **Ctrl+F** to find that event in each log.

In development builds, select **MCP diagnostics** next to **Mark logs** in the top toolbar. Share selected channels with a read-only MCP client on the same subnet over HTTP. Sharing is off by default. Each session requires a token unless you turn off authentication for that session. Use a trusted network because tokens and logs travel in plain text. See the [LAN setup guide (Chinese)](docs/mcp.md).

For hardware, run `.\dist\MultiSerialQt.exe --language en`, add a channel, choose the port and baud rate, and connect. The app starts with no connections. Press **F2** to give each device a temporary name.

## Inspect traffic

The development build keeps up to 10,000 lines per channel, with a separate cap of about two million characters. Use **Text log** to keep writing to a file as older lines leave the monitor.

- Read UTF-8 logs or HEX bytes. Use **F11** to focus on one channel while the others keep receiving.
- Search with **Ctrl+F** and jump with **F3** or **Shift+F3**. In matching-lines mode, `timeout,error` matches either term.
- Save the retained text log or record incoming raw bytes to a binary file.
- Split frames by delimiter or fixed length. Validate CRC16/Modbus, SUM8 or XOR8. Select bytes to create fields, then step through the captured frames.

![Frame timing and byte inspection in the demo](docs/images/protocol-en.png)

For example, given `01 03 00 00 00 0A C5 CD`, choose a fixed length of 8 and CRC16/Modbus. Reading a big-endian unsigned 16-bit integer at zero-based offset 4 yields 10. The checksum option does not implement the full Modbus RTU protocol.

See the [detailed manual in Chinese](docs/user-guide.md) for buffering limits, framing rules and shortcuts.

## License

© MultiCOMLab. Original project code is licensed under [GPL-3.0-only](LICENSE). Qt and other third-party components retain their own terms. See [third-party notices](THIRD_PARTY_NOTICES.md) and [license materials](licenses/README.md).

Open **More → About** to download application and Qt sources or read the GPL, LGPL and third-party notices offline. The Windows reference build dynamically links Qt 6.8.3 under LGPLv3. You may replace the Qt libraries with compatible builds. See `SOURCES.md` beside the executable for checksums, build instructions and replacement steps. Before redistribution, see the [distribution checklist](docs/distribution.md).
