# Windows 分发检查清单 · Windows distribution checklist

适用于 MultiSerial 官方 Windows x64 构建和未修改的 Qt 6.8.3 MSVC 2022 套件。换用其他 Qt 版本、修改 Qt、改变链接方式或增加插件时，请重新核对对应源代码、许可证、版权声明和构建步骤。

## 准备发布

1. 从已推送的公开仓库检出干净的 main 分支。按 [README](../README.md) 运行 `build.ps1`，为发布指定空的输出目录。保留构建日志、提交号和源代码副本。不要从正在使用的调试目录复制日志或旧程序。
2. 核对 `SOURCES.md` 中的 Git 提交与发布版本完全一致。打开“更多 → 关于”，确认程序里的源码链接与文件相同。若显示“开发构建”，请先解决来源不明的问题，或另行随附该次构建的完整源码和构建说明。手动运行 CMake 时默认按开发构建处理。
3. 保留 `LICENSE`、`THIRD_PARTY_NOTICES.md`、`SOURCES.md` 和完整的 `licenses/`。使用独立的 Qt DLL 和插件。不得限制用户替换兼容的 Qt 库、运行修改版或为调试这些修改进行逆向工程。另行核实 Microsoft 运行库及 Windows SDK 文件的分发权。
4. 在线分发时，在**二进制下载按钮旁**列出应用源码、构建说明和两个 Qt 源码的免费下载链接。可直接复制本次生成的 `SOURCES.md` 内容。用未登录的浏览器验证下载并保存副本。持续检查链接，失效时用保留的副本补上。提供方仍负责源码可用性。
5. 离线分发时，随程序提供对应提交的完整应用源码、构建脚本、两份 Qt 源码和任何修改。只有许可证文件不足以替代源码。

## 备份 Qt 源码

在源码根目录运行以下命令。脚本只下载官方归档并核验 SHA-256。已有文件校验失败时保留原件并停止。日常编译不会自动下载或发布文件。

```powershell
.\tools\Get-QtSources.ps1 -Destination '.\build\qt-sources'
```

发布前把核验通过的两份文件保存到独立、长期保留的位置。修改过 Qt 时还需提供实际修改和对应的构建脚本。官方套件的配置参数见 [Qt Base](../licenses/sbom/qtbase-6.8.3.spdx) 和 [Qt Serial Port](../licenses/sbom/qtserialport-6.8.3.spdx) 中的 PackageComment。

## English

Build from a clean, published main checkout with `build.ps1` and a fresh output directory. Check that the commit in `SOURCES.md` matches the code you built. A development build needs its own exact sources. Include all notice files and `licenses/`, keep Qt replaceable and allow debugging of modified libraries. Review the redistribution terms for Microsoft files separately.

For online downloads, put working links to the exact application and Qt sources and build instructions next to the binary, free of additional charge. Keep copies and restore access if a host becomes unavailable. For offline delivery, include the sources, build scripts and any modifications. The command above downloads and verifies the reference Qt archives. Preserve those files outside the build tree.

See [GPL v3 §6](../LICENSE), [LGPL v3 §4](../licenses/qtbase/LICENSES/LGPL-3.0-only.txt) and [Qt’s licensing guidance](https://www.qt.io/development/open-source-lgpl-obligations).
