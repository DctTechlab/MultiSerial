param(
    [string]$QtRoot = '',
    [ValidateSet('Release', 'Debug')][string]$Configuration = 'Release',
    [switch]$SkipTests,
    [string]$OutputDirectory = ''
)
$ErrorActionPreference = 'Stop'
$projectDir = $PSScriptRoot
if (-not $QtRoot) { $QtRoot = $env:QT_ROOT_DIR }
if (-not $QtRoot) { $QtRoot = 'C:\Qt\6.8.3\msvc2022_64' }
if (-not (Test-Path -LiteralPath (Join-Path $QtRoot 'bin\Qt6Core.dll'))) { throw '请通过 -QtRoot 指定 Qt 6 MSVC2022 64位套件目录（需要 Widgets、SerialPort、Test）。' }

# 生成器、CMake 和 VC 运行库都取自同一个 Visual Studio 安装。优先用 2022，没有时才用其他版本。
$vswhereTool = 'C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe'
if (-not (Test-Path -LiteralPath $vswhereTool)) { throw '未找到 Visual Studio（缺少 vswhere.exe）。请安装 Visual Studio 2022 或其生成工具，并勾选 C++ 桌面开发。' }
$vsQuery = @('-products', '*', '-requires', 'Microsoft.VisualStudio.Component.VC.Tools.x86.x64', '-latest')
$vsRange = @('-version', '[17.0,18.0)')
$vsRoot = & $vswhereTool @vsQuery @vsRange -property installationPath | Select-Object -First 1
if (-not $vsRoot) {
    $vsRange = @()
    $vsRoot = & $vswhereTool @vsQuery -property installationPath | Select-Object -First 1
}
if (-not $vsRoot) { throw '未找到带 C++ 工具的 Visual Studio。请安装 Visual Studio 2022 或其生成工具，并勾选 C++ 桌面开发。' }
$vsVersion = & $vswhereTool @vsQuery @vsRange -property installationVersion | Select-Object -First 1
$generators = @{ 16 = 'Visual Studio 16 2019'; 17 = 'Visual Studio 17 2022'; 18 = 'Visual Studio 18 2026' }
$generator = $generators[([version]$vsVersion).Major]
if (-not $generator) { throw "不支持这个版本的 Visual Studio（$vsVersion）。请安装 Visual Studio 2022。" }
$cmakeTool = Join-Path $vsRoot 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
if (-not (Test-Path -LiteralPath $cmakeTool)) { $cmakeTool = (Get-Command cmake -ErrorAction SilentlyContinue).Source }
if (-not $cmakeTool -or -not (Test-Path -LiteralPath $cmakeTool)) { throw '未找到 CMake。请安装 CMake 或 Visual Studio C++ CMake 工具。' }

$buildDir = Join-Path $projectDir 'build'
$distDir = if ($OutputDirectory) {
    if ([IO.Path]::IsPathRooted($OutputDirectory)) { [IO.Path]::GetFullPath($OutputDirectory) }
    else { [IO.Path]::GetFullPath((Join-Path $projectDir $OutputDirectory)) }
} else { Join-Path $projectDir 'dist' }
# windeployqt 先部署到这里，再只把内容有变化的文件同步到输出目录。
$stageDir = Join-Path $buildDir "deploy-$Configuration"
if ($distDir.TrimEnd('\') -ieq $stageDir) { throw "输出目录不能是脚本自用的临时目录：$stageDir" }
$exeName = 'MultiSerialQt.exe'
$distExe = Join-Path $distDir $exeName

function Test-FileLocked([string]$path) {
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) { return $false }
    try {
        $stream = [IO.File]::Open($path, [IO.FileMode]::Open, [IO.FileAccess]::ReadWrite, [IO.FileShare]::None)
        $stream.Close()
        return $false
    } catch [IO.IOException] { return $true }
    catch [UnauthorizedAccessException] { return $true }
}
function Test-SameContent([string]$a, [string]$b) {
    if (-not (Test-Path -LiteralPath $a -PathType Leaf) -or -not (Test-Path -LiteralPath $b -PathType Leaf)) { return $false }
    if ((Get-Item -LiteralPath $a).Length -ne (Get-Item -LiteralPath $b).Length) { return $false }
    return (Get-FileHash -LiteralPath $a -Algorithm SHA256).Hash -eq (Get-FileHash -LiteralPath $b -Algorithm SHA256).Hash
}
# 上次更新时改名留下的旧程序：已经没人用的删掉，还在运行的留着。
function Remove-OldExecutables {
    if (-not (Test-Path -LiteralPath $distDir)) { return }
    foreach ($old in @(Get-ChildItem -LiteralPath $distDir -Filter 'MultiSerialQt.old*.exe' -File)) {
        if (-not (Test-FileLocked $old.FullName)) { Remove-Item -LiteralPath $old.FullName -Force -ErrorAction SilentlyContinue }
    }
}

Remove-OldExecutables
$exeInUse = Test-FileLocked $distExe
if ($exeInUse) {
    Write-Output "$distExe 正在运行。不会结束它，编译和测试照常进行；完成后把旧程序改名为 MultiSerialQt.old.exe，再放入新程序。"
}

$savedPath = $env:PATH
try {
    $env:PATH = (Join-Path $QtRoot 'bin') + ';' + $env:PATH
    # Never label a dirty worktree, fork or unpublished commit as public source.
    $revision = ''
    if ((Test-Path -LiteralPath (Join-Path $projectDir '.git')) -and (Get-Command git -ErrorAction SilentlyContinue)) {
        $origin = git -C $projectDir remote get-url origin 2>$null
        if ($LASTEXITCODE -eq 0 -and $origin -match '^(https://github\.com/|git@github\.com:)usejuyotemu82-boop/MultiSerial(\.git)?$') {
            $head = git -C $projectDir rev-parse --verify HEAD
            $published = git -C $projectDir rev-parse --verify refs/remotes/origin/main 2>$null
            $onMain = $head -and $head -eq $published
            # main can advance while a tagged Actions build is queued.
            if (!$onMain -and $env:GITHUB_ACTIONS -eq 'true' -and $env:GITHUB_REF_TYPE -eq 'tag' -and
                $head -and $published -and $head -eq $env:GITHUB_SHA) {
                git -C $projectDir merge-base --is-ancestor $head $published
                $onMain = $LASTEXITCODE -eq 0
            }
            if ($onMain) {
                $changes = git -C $projectDir status --porcelain
                if ($LASTEXITCODE -eq 0 -and -not $changes) { $revision = $head }
            }
        }
    }
    if (-not $revision) { Write-Warning '未确认当前源码与公开分支一致。此构建仅供开发，请勿直接分发。' }
    & $cmakeTool -S $projectDir -B $buildDir -G $generator -A x64 "-DCMAKE_GENERATOR_INSTANCE=$($vsRoot -replace '\\', '/')" "-DCMAKE_PREFIX_PATH=$QtRoot" '-DBUILD_TESTING=ON' "-DMULTISERIAL_SOURCE_REVISION=$revision"
    if ($LASTEXITCODE -ne 0) { throw 'CMake 配置失败。如果更换过 Visual Studio 或 Qt，请删除 build 目录后重试。' }
    & $cmakeTool --build $buildDir --config $Configuration --parallel
    if ($LASTEXITCODE -ne 0) { throw '编译失败。' }
    if (-not $SkipTests) {
        & (Join-Path (Split-Path $cmakeTool -Parent) 'ctest.exe') --test-dir $buildDir -C $Configuration --output-on-failure
        if ($LASTEXITCODE -ne 0) { throw '测试未通过。' }
    }

    # 1. 在临时目录里备齐要交付的全部文件。
    if (Test-Path -LiteralPath $stageDir) {
        $stage = Get-Item -LiteralPath $stageDir -Force
        $build = Get-Item -LiteralPath $buildDir -Force
        if (-not $stage.PSIsContainer -or $stage.Parent.FullName -ine $build.FullName -or
            ($stage.Attributes -band [IO.FileAttributes]::ReparsePoint) -or
            ($build.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
            throw "无法确认临时部署目录的位置：$stageDir"
        }
        Remove-Item -LiteralPath $stage.FullName -Recurse -Force
    }
    New-Item -ItemType Directory -Path $stageDir -Force | Out-Null
    $stageExe = Join-Path $stageDir $exeName
    Copy-Item -LiteralPath (Join-Path $buildDir "$Configuration\$exeName") -Destination $stageExe
    # 程序使用 PNG/ICO。完整 Qt 套件中的 SVG 插件会额外引入 Qt6Svg.dll。
    & (Join-Path $QtRoot 'bin\windeployqt.exe') "--$($Configuration.ToLowerInvariant())" --no-translations --no-opengl-sw --no-compiler-runtime `
        --skip-plugin-types 'generic,networkinformation,tls,iconengines' --exclude-plugins 'qgif,qjpeg,qsvg,qsvgicon' --dir $stageDir $stageExe
    if ($LASTEXITCODE -ne 0) { throw 'Qt 运行库部署失败。' }
    if ($Configuration -eq 'Release') {
        $redistRoot = Join-Path $vsRoot 'VC\Redist\MSVC'
        $crtDir = $null
        if (Test-Path -LiteralPath $redistRoot) {
            $crtDir = Get-ChildItem -LiteralPath $redistRoot -Directory |
                Where-Object { $_.Name -match '^\d+\.\d+\.\d+$' } |
                Sort-Object { [version]$_.Name } -Descending |
                ForEach-Object { Get-ChildItem -LiteralPath (Join-Path $_.FullName 'x64') -Directory -Filter 'Microsoft.VC*.CRT' -ErrorAction SilentlyContinue } |
                Select-Object -First 1 -ExpandProperty FullName
        }
        if (-not $crtDir) { throw "未找到 MSVC 可再发行运行库目录：$redistRoot" }
        # 只带 C/C++ 运行库本身，不带 concrt140、vccorlib140。
        Get-ChildItem -LiteralPath $crtDir -File |
            Where-Object { $_.Name -like 'msvcp140*.dll' -or $_.Name -like 'vcruntime140*.dll' } |
            Copy-Item -Destination $stageDir
    }
    & $cmakeTool --install $buildDir --config $Configuration --component Notices --prefix $stageDir | Out-Null
    if ($LASTEXITCODE -ne 0) { throw '无法部署许可和源码说明。' }
    foreach ($notice in 'LICENSE','THIRD_PARTY_NOTICES.md','SOURCES.md','licenses\qtbase\LICENSES\LGPL-3.0-only.txt','licenses\qtserialport\LICENSES\LGPL-3.0-only.txt') {
        if (-not (Test-Path -LiteralPath (Join-Path $stageDir $notice) -PathType Leaf)) { throw "缺少许可资料：$notice" }
    }

    # 2. 找出内容有变化的文件。要换的文件里只要有一个被占用，就在改动输出目录之前停下。
    New-Item -ItemType Directory -Path $distDir -Force | Out-Null
    $stagePrefix = $stageDir.TrimEnd('\') + '\'
    $staged = @(Get-ChildItem -LiteralPath $stageDir -Recurse -File | ForEach-Object { $_.FullName.Substring($stagePrefix.Length) })
    $changed = @($staged | Where-Object {
        $_ -ine $exeName -and -not (Test-SameContent (Join-Path $stageDir $_) (Join-Path $distDir $_))
    })
    $locked = @($changed | Where-Object { Test-FileLocked (Join-Path $distDir $_) })
    if ($locked.Count -gt 0) {
        throw "以下文件需要更新，但正被运行中的程序占用：$($locked -join '、')。请关闭 MultiSerialQt 后重新运行本脚本。输出目录没有被改动。"
    }
    foreach ($relative in $changed) {
        $target = Join-Path $distDir $relative
        New-Item -ItemType Directory -Path (Split-Path $target -Parent) -Force | Out-Null
        Copy-Item -LiteralPath (Join-Path $stageDir $relative) -Destination $target -Force
    }

    # 3. 换主程序。运行中的 exe 不能覆盖，但可以改名。
    $renamedTo = ''
    if (-not (Test-SameContent $stageExe $distExe)) {
        # 先在同一目录写完新 EXE。磁盘满或复制中断时，原启动文件仍然可用。
        $incomingExe = Join-Path $distDir ("MultiSerialQt.{0}.tmp" -f [guid]::NewGuid())
        try {
            [IO.File]::Copy($stageExe, $incomingExe)
            if (-not (Test-Path -LiteralPath $distExe)) {
                [IO.File]::Move($incomingExe, $distExe)
            } elseif (Test-FileLocked $distExe) {
                Remove-OldExecutables
                $oldName = 'MultiSerialQt.old.exe'
                for ($i = 2; (Test-Path -LiteralPath (Join-Path $distDir $oldName)) -and $i -le 20; $i++) { $oldName = "MultiSerialQt.old.$i.exe" }
                if (Test-Path -LiteralPath (Join-Path $distDir $oldName)) { throw '输出目录里仍在运行的旧程序太多。请关闭 MultiSerialQt 后重新运行本脚本。' }
                $oldExe = Join-Path $distDir $oldName
                [IO.File]::Move($distExe, $oldExe)
                try { [IO.File]::Move($incomingExe, $distExe) }
                catch {
                    [IO.File]::Move($oldExe, $distExe)
                    throw
                }
                $renamedTo = $oldName
            } else {
                [IO.File]::Replace($incomingExe, $distExe, [System.Management.Automation.Language.NullString]::Value)
            }
        } finally {
            if ([IO.File]::Exists($incomingExe)) { [IO.File]::Delete($incomingExe) }
        }
    }

    # 4. 清理以前部署过、现在不再需要的文件。
    #    每次部署后把本次放进输出目录的文件清单写入 .deployed-files.txt；下次运行时，
    #    上次清单里有、这次不再部署的文件就是多余的（换了 Debug/Release，或去掉了某个依赖）。
    #    没有清单的旧目录按下面的固定名单处理。两者之外的文件（录制、日志等）一概不动。
    $manifestName = '.deployed-files.txt'
    $manifestPath = Join-Path $distDir $manifestName
    $utf8 = New-Object Text.UTF8Encoding $false
    $stagedSet = New-Object 'Collections.Generic.HashSet[string]' ([StringComparer]::OrdinalIgnoreCase)
    foreach ($relative in $staged) { [void]$stagedSet.Add($relative) }
    $obsolete = @(
        'Qt6Network.dll', 'Qt6Networkd.dll',
        'tls\qcertonlybackend.dll', 'tls\qschannelbackend.dll', 'tls\qcertonlybackendd.dll', 'tls\qschannelbackendd.dll',
        'networkinformation\qnetworklistmanager.dll', 'networkinformation\qnetworklistmanagerd.dll',
        'generic\qtuiotouchplugin.dll', 'generic\qtuiotouchplugind.dll',
        'imageformats\qgif.dll', 'imageformats\qjpeg.dll', 'imageformats\qgifd.dll', 'imageformats\qjpegd.dll',
        'concrt140.dll', 'vccorlib140.dll'
    )
    if (Test-Path -LiteralPath $manifestPath -PathType Leaf) {
        $obsolete += @([IO.File]::ReadAllLines($manifestPath, $utf8) | ForEach-Object { $_.Trim() } | Where-Object { $_ })
    }
    $distPrefix = $distDir.TrimEnd('\') + '\'
    $kept = @()
    $emptied = @()
    foreach ($relative in ($obsolete | Sort-Object -Unique)) {
        if ($stagedSet.Contains($relative) -or $relative -ieq $manifestName) { continue }
        # 清单是普通文本文件。只接受落在输出目录里面的相对路径，其他写法一律忽略。
        if ([IO.Path]::IsPathRooted($relative) -or $relative -match '(^|[\\/])\.\.([\\/]|$)') { continue }
        $path = [IO.Path]::GetFullPath((Join-Path $distDir $relative))
        if (-not $path.StartsWith($distPrefix, [StringComparison]::OrdinalIgnoreCase)) { continue }
        if (-not (Test-Path -LiteralPath $path -PathType Leaf)) { continue }
        if (Test-FileLocked $path) { $kept += $relative; continue }
        Remove-Item -LiteralPath $path -Force
        $emptied += Split-Path $path -Parent
    }
    # 删空了的子目录一并去掉；目录里还有别的文件就留着。
    foreach ($folder in ($emptied | Sort-Object -Unique | Sort-Object Length -Descending)) {
        while ($folder.StartsWith($distPrefix, [StringComparison]::OrdinalIgnoreCase) -and
               (Test-Path -LiteralPath $folder -PathType Container) -and -not (Get-ChildItem -LiteralPath $folder -Force)) {
            Remove-Item -LiteralPath $folder
            $folder = Split-Path $folder -Parent
        }
    }
    foreach ($folder in 'tls', 'networkinformation', 'generic') {
        $path = Join-Path $distDir $folder
        if ((Test-Path -LiteralPath $path -PathType Container) -and -not (Get-ChildItem -LiteralPath $path -Force)) { Remove-Item -LiteralPath $path }
    }
    # 被占用而没删掉的文件留在清单里，下次运行时再清理。
    [IO.File]::WriteAllLines($manifestPath, [string[]]@(@($staged) + @($kept) | Sort-Object -Unique), $utf8)
    if ($kept.Count -gt 0) { Write-Output "这些不再需要的文件正被占用，下次运行本脚本时再清理：$($kept -join '、')" }

    Write-Output "可运行程序：$distExe"
    if ($renamedTo) {
        Write-Output "正在运行的仍是旧版本（已改名为 $renamedTo）。关闭它再启动，用的就是新版本；旧文件下次运行本脚本时自动删除。"
    }
} finally { $env:PATH = $savedPath }
