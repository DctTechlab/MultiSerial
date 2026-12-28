# Third-party components

This application dynamically links Qt 6.8.3 Core, Gui, Widgets and SerialPort from the official open-source Qt distribution. Qt Network and the network information, TLS, generic touch-input, GIF and JPEG plugins are not deployed (`build.ps1` passes `--skip-plugin-types generic,networkinformation,tls --exclude-plugins qgif,qjpeg` to windeployqt). The deployed Qt plugins are the Windows platform plugin, the Windows style plugin and the ICO image format plugin. Qt libraries are distributed as separate DLLs and can be replaced with compatible builds.

- Qt: https://www.qt.io/
- Qt licensing information: https://www.qt.io/licensing/open-source-lgpl-obligations
- Qt 6.8.3 source archive directory: https://download.qt.io/archive/qt/6.8/6.8.3/submodules/
- Qt Base v6.8.3 sources: https://code.qt.io/cgit/qt/qtbase.git/tree/?h=v6.8.3
- Qt SerialPort v6.8.3 sources: https://code.qt.io/cgit/qt/qtserialport.git/tree/?h=v6.8.3

Qt open-source components contain LGPLv3/GPL licensing alternatives and third-party notices. See the upstream license texts and notices collected in `licenses/` and the exact source archives above. Qt source code has not been modified by this project.

The packaged Windows runtime may include Microsoft Visual C++ runtime DLLs. They are not deployed by Qt's windeployqt (the build script runs it with `--no-compiler-runtime`); `build.ps1` copies `msvcp140*.dll` and `vcruntime140*.dll` for Release builds from the redistributable directory of the same Visual Studio installation that compiled the program (`VC\Redist\MSVC\<version>\x64\Microsoft.VC*.CRT`, which is `Microsoft.VC143.CRT` for Visual Studio 2022). These are Microsoft components, subject to their applicable redistributable terms.

MultiSerial application code is licensed under GPL-3.0-only. See LICENSE. The project repository is https://github.com/usejuyotemu82-boop/MultiSerial . If you distribute binaries, provide the corresponding sources and build instructions for the exact versions you ship, including applicable Qt sources and any changes. A link to the latest branch alone does not identify those sources.
