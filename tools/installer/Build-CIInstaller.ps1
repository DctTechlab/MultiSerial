# Only run on the disposable Windows runner. Local builds use New-Installer.ps1.
$ErrorActionPreference = 'Stop'
if ($env:GITHUB_ACTIONS -ne 'true' -or $env:CI_RUNNER -ne 'github-hosted' -or
    !$IsWindows -or !$env:RUNNER_TEMP) { throw 'Expected a GitHub-hosted Windows runner.' }

function Save-VerifiedFile($Url, $Path, $Sha256) {
    Invoke-WebRequest -Uri $Url -OutFile $Path -MaximumRetryCount 2 -RetryIntervalSec 5
    if ((Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash -ne $Sha256) {
        throw "Checksum mismatch for $Url"
    }
}

function Invoke-Setup($File, $Arguments) {
    $process = Start-Process -FilePath $File -WindowStyle Hidden -Wait -PassThru -ArgumentList $Arguments
    if ($process.ExitCode -ne 0) { throw "$File exited with $($process.ExitCode)" }
}

$temp = $env:RUNNER_TEMP
$compiler = Join-Path $temp 'inno'
$bootstrap = Join-Path $temp 'innosetup-6.7.3.exe'
Save-VerifiedFile 'https://github.com/jrsoftware/issrc/releases/download/is-6_7_3/innosetup-6.7.3.exe' $bootstrap `
    '9c73c3bae7ed48d44112a0f48e66742c00090bdb5bef71d9d3c056c66e97b732'
$quiet = @('/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART','/SP-')
Invoke-Setup $bootstrap ($quiet + @('/CURRENTUSER','/NOICONS',"/DIR=`"$compiler`""))
Save-VerifiedFile 'https://raw.githubusercontent.com/kira-96/Inno-Setup-Chinese-Simplified-Translation/1ff90acc4ed4aee82b1cda43253243deee3daed4/ChineseSimplified.isl' `
    (Join-Path $compiler 'Languages\ChineseSimplified.isl') 'bf0751fa176569c6faa2f6e17ed2734617bef325d5cc06eae030fdd0258ee778'
& "$PSScriptRoot\New-Installer.ps1" -IsccPath "$compiler\ISCC.exe"

$name = 'MultiSerial-win64-Setup.exe'
$setup = (Get-Item "out\$name").FullName
$sha = (Get-FileHash -LiteralPath $setup).Hash.ToLowerInvariant()
if ((Get-Content "$setup.sha256" -Raw).Trim() -cne "$sha  $name") { throw 'Incorrect installer checksum' }

# Check the installed files, not the staging directory. No real serial devices are used.
$app = Join-Path $temp 'MultiSerial-test'
Invoke-Setup $setup ($quiet + @('/LANG=zh',"/DIR=`"$app`""))
try {
    foreach ($relative in Get-Content dist\.deployed-files.txt) {
        if ((Get-FileHash -LiteralPath "dist\$relative").Hash -ne (Get-FileHash -LiteralPath "$app\$relative").Hash) {
            throw "Installed file mismatch: $relative"
        }
    }
    $image = Join-Path $temp 'demo.png'
    Invoke-Setup "$app\MultiSerialQt.exe" @('--demo','--screenshot',"`"$image`"")
    if ((Get-Item $image).Length -lt 10000) { throw 'Demo did not render' }
} finally {
    Invoke-Setup "$app\unins000.exe" $quiet
}
if (Test-Path "$app\MultiSerialQt.exe") { throw 'Uninstall failed' }
Write-Output 'Installed files, demo launch and uninstall verified.'

$sources = Get-Content -LiteralPath dist\SOURCES.md -Raw -Encoding UTF8
$version = (Get-Item -LiteralPath dist\MultiSerialQt.exe).VersionInfo.ProductVersion
$changelog = Get-Content -LiteralPath CHANGELOG.md -Raw -Encoding UTF8
$section = $changelog.Replace("`r`n", "`n") -split '(?m)^## ' |
    Where-Object { $_.StartsWith("$version`n") } | Select-Object -First 1
$changes = if ($section) { "## 更新内容 · What's new`n`n" + $section.Substring($version.Length).Trim() }
@"
$changes

## Windows x64

升级前请保存日志并退出旧版。下载 **$name**，双击安装。可选择简体中文或英文，安装后从开始菜单启动 MultiSerial。

Before upgrading, save your logs and close MultiSerial. Run **$name** and choose Chinese or English during setup.

安装包未签名。The installer is unsigned.

SHA-256 ``$sha``

## 对应源码 · Corresponding source

$sources
"@ | Set-Content -LiteralPath out\release-notes.md -Encoding utf8
