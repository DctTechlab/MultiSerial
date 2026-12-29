# Windows 分发检查清单 · Windows distribution checklist

适用于 MultiSerial 官方 Windows x64 构建和未修改的 Qt 6.8.3 MSVC 2022 套件。换用其他 Qt 版本、修改 Qt、改变链接方式或增加插件时，请重新核对对应源代码、许可证、版权声明和构建步骤。

## 准备发布

1. 从已推送的公开仓库检出干净的 main 分支。按 [README](../README.md) 运行 `build.ps1`，为发布指定空的输出目录。保留构建日志、提交号和源代码副本。不要从正在使用的调试目录复制日志或旧程序。
2. 核对 `SOURCES.md` 中的 Git 提交与发布版本完全一致。打开“更多 → 关于”，确认程序里的源码链接与文件相同。若显示“开发构建”，请先解决来源不明的问题，或另行随附该次构建的完整源码和构建说明。手动运行 CMake 时默认按开发构建处理。
3. 保留 `LICENSE`、`THIRD_PARTY_NOTICES.md`、`SOURCES.md` 和完整的 `licenses/`。使用独立的 Qt DLL 和插件。不得限制用户替换兼容的 Qt 库、运行修改版或为调试这些修改进行逆向工程。另行核实 Microsoft 运行库及 Windows SDK 文件的分发权。
4. 在线分发时，在**二进制下载按钮旁**列出应用源码、构建说明和两个 Qt 源码的免费下载链接。可直接复制本次生成的 `SOURCES.md` 内容。用未登录的浏览器验证下载并保存副本。持续检查链接，失效时用保留的副本补上。提供方仍负责源码可用性。
5. 离线分发时，随程序提供对应提交的完整应用源码、构建脚本、两份 Qt 源码和任何修改。只有许可证文件不足以替代源码。

## 用版本标签自动发布

公开仓库的 [Windows 工作流](../.github/workflows/windows.yml) 对拉取请求运行编译和测试。推送到 `main` 或手动运行 `main` 时，还会制作安装包，检查安装文件、启动模拟演示并卸载。通过后可在本次 Actions 运行页面下载 `windows-x64`，保留 14 天。这些操作不会创建 Release。

**只有仓库所有者推送新版本标签才会自动公开发布。** 请先把 `CMakeLists.txt` 中的四段版本号和 `README.md` 中的版本一起更新，提交并推送到 `main`。在准备发布的提交上执行以下命令。示例中的版本号请按实际版本替换。

```powershell
git tag v1.0.0.1
git push origin refs/tags/v1.0.0.1
```

标签格式为小写 `v` 加四段数字。提交必须在 `main` 的历史中，版本必须高于当前正式版。标签触发的工作流会重新编译、测试和打包，核对标签、程序版本、源码链接与校验文件。通过后自动发布安装程序和 SHA-256 文件，附上对应源码、构建说明和 Qt 源码链接，并核对 GitHub 上的附件摘要。安装包未签名。

如果检查失败，请从 Actions 日志定位原因。网络故障可以重新运行原标签的工作流。若需改动代码，请使用新版本号和新标签，避免移动已公开的标签。手动创建 Release 不是触发步骤。

## 在本机生成 Windows 安装包

使用带简体中文语言文件的 Inno Setup 6.7 和 PowerShell 7。在已发布的干净提交上执行以下命令，确保 `dist` 是本次生成的目录。

```powershell
.\build.ps1 -Configuration Release -OutputDirectory .\dist
.\tools\installer\New-Installer.ps1
```

可用 `-IsccPath` 指定编译器路径。脚本核对提交、分发文件清单和许可声明，在 `out` 生成安装程序及 SHA-256 校验文件。运行库或插件变化时，先复核分发文件再更新脚本。日常构建不会打包或上传。签名后需要重新计算校验值。

安装向导默认安装到当前用户的 `%LOCALAPPDATA%\Programs\MultiSerial`，可改目录并选择桌面快捷方式。升级前请退出已安装的程序。发布前测试安装、启动、覆盖升级及卸载。将安装程序和校验文件放入同一份 Release 草稿，按上述清单补上源码链接后再发布。

**保留附件文件名**。每个正式版本都上传 `MultiSerial-win64-Setup.exe` 和 `MultiSerial-win64-Setup.exe.sha256`，版本号写在 Git 标签和程序属性里。发布后用 [README 下载按钮](https://github.com/usejuyotemu82-boop/MultiSerial/releases/latest/download/MultiSerial-win64-Setup.exe) 下载一次，确认 SHA-256 与本次安装包一致。

## 备份 Qt 源码

在源码根目录运行以下命令。脚本只下载官方归档并核验 SHA-256。已有文件校验失败时保留原件并停止。日常编译不会自动下载或发布文件。

```powershell
.\tools\Get-QtSources.ps1 -Destination '.\build\qt-sources'
```

发布前把核验通过的两份文件保存到独立、长期保留的位置。修改过 Qt 时还需提供实际修改和对应的构建脚本。官方套件的配置参数见 [Qt Base](../licenses/sbom/qtbase-6.8.3.spdx) 和 [Qt Serial Port](../licenses/sbom/qtserialport-6.8.3.spdx) 中的 PackageComment。

## English

The official workflow tests pull requests and packages pushes to `main` without creating a release. To publish, update the version in CMake and the README, push the commit to `main`, then push a new matching tag such as `v1.0.0.1`. Only a new tag pushed by the repository owner starts automatic publication. The version must be newer than the latest release. The workflow tests the installed app and publishes the unsigned installer and checksum with source links.

For a per-user Windows installer, install Inno Setup 6.7 with Simplified Chinese and run the two commands above in PowerShell 7. Upload the installer and SHA-256 file from `out` together. Keep the name `MultiSerial-win64-Setup.exe` for every stable release so the README download button keeps working. Recalculate the checksum after signing. Test installation, launch, upgrade and removal before publishing.

Build from a clean, published main checkout with `build.ps1` and a fresh output directory. Check that the commit in `SOURCES.md` matches the code you built. A development build needs its own exact sources. Include all notice files and `licenses/`, keep Qt replaceable and allow debugging of modified libraries. Review the redistribution terms for Microsoft files separately.

For online downloads, put working links to the exact application and Qt sources and build instructions next to the binary, free of additional charge. Keep copies and restore access if a host becomes unavailable. For offline delivery, include the sources, build scripts and any modifications. The command above downloads and verifies the reference Qt archives. Preserve those files outside the build tree.

See [GPL v3 §6](../LICENSE), [LGPL v3 §4](../licenses/qtbase/LICENSES/LGPL-3.0-only.txt) and [Qt’s licensing guidance](https://www.qt.io/development/open-source-lgpl-obligations).
