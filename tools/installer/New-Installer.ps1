[CmdletBinding()]
param(
    [string]$IsccPath = (Join-Path ([Environment]::GetFolderPath('ProgramFilesX86')) 'Inno Setup 6\ISCC.exe')
)
$ErrorActionPreference = 'Stop'
$root = (Get-Item -LiteralPath $PSScriptRoot).Parent.Parent.FullName
$dist = Join-Path $root 'dist'
$out = Join-Path $root 'out'
if (-not (Test-Path -LiteralPath $IsccPath -PathType Leaf)) {
    throw 'Install Inno Setup 6 with Simplified Chinese or specify -IsccPath.'
}

# Only ship files from the reference Windows x64 build. Ignore unrelated files in dist.
$files = @(
    'MultiSerialQt.exe', 'Qt6Core.dll', 'Qt6Gui.dll', 'Qt6SerialPort.dll', 'Qt6Widgets.dll',
    'Qt6Network.dll',
    'imageformats\qico.dll', 'platforms\qwindows.dll', 'styles\qmodernwindowsstyle.dll',
    'D3Dcompiler_47.dll', 'msvcp140.dll', 'msvcp140_1.dll', 'msvcp140_2.dll',
    'msvcp140_atomic_wait.dll', 'msvcp140_codecvt_ids.dll', 'vcruntime140.dll',
    'vcruntime140_1.dll', 'vcruntime140_threads.dll', 'LICENSE', 'THIRD_PARTY_NOTICES.md', 'SOURCES.md'
)
$files += @(Get-ChildItem -LiteralPath (Join-Path $root 'licenses') -File -Recurse |
    ForEach-Object { $_.FullName.Substring($root.Length + 1) })
$manifest = Get-Content -LiteralPath (Join-Path $dist '.deployed-files.txt') -Encoding UTF8
$changes = Compare-Object $files $manifest
if ($changes) { throw "Review unexpected or missing deployment files: $($changes.InputObject -join ', ')" }

$version = (Get-Item -LiteralPath (Join-Path $dist 'MultiSerialQt.exe')).VersionInfo.ProductVersion
$sources = Get-Content -LiteralPath (Join-Path $dist 'SOURCES.md') -Raw -Encoding UTF8
if ($version -notmatch '^\d+\.\d+\.\d+\.\d+$' -or !$sources.Contains("MultiSerial $version") -or
    $sources -notmatch '(?m)^Git . ([a-f0-9]{40})\r?$' -or !$sources.Contains("/archive/$($Matches[1]).tar.gz")) {
    throw 'Expected a published Release build with a matching version and source link in SOURCES.md.'
}

$revision = $Matches[1]
if ((git -C $root rev-parse HEAD) -ne $revision) {
    throw 'Rebuild from the published commit before creating the installer.'
}

[void][IO.Directory]::CreateDirectory($out)
$stage = Join-Path $out ('payload-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $stage | Out-Null
try {
    foreach ($relative in $files) {
        $src = Join-Path $dist $relative
        if ($relative -eq 'THIRD_PARTY_NOTICES.md') {
            # Git may check Markdown out with either LF or CRLF.
            $deployed = Get-Content -LiteralPath $src -Raw -Encoding UTF8
            $original = Get-Content -LiteralPath (Join-Path $root $relative) -Raw -Encoding UTF8
            if ($deployed.Replace("`r`n", "`n") -cne $original.Replace("`r`n", "`n")) {
                throw "Notice mismatch: $relative"
            }
        } elseif ($relative -like 'licenses\*' -or $relative -eq 'LICENSE') {
            if ((Get-FileHash -LiteralPath $src).Hash -ne (Get-FileHash -LiteralPath (Join-Path $root $relative)).Hash) {
                throw "Notice mismatch: $relative"
            }
        }
        $target = Join-Path $stage $relative
        [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($target))
        Copy-Item -LiteralPath $src -Destination $target
    }
    & $IsccPath '/Q' "/DPayload=$stage" "/O$out" (Join-Path $PSScriptRoot 'MultiSerial.iss')
    if ($LASTEXITCODE -ne 0) { throw "Inno Setup failed ($LASTEXITCODE)." }
    $name = 'MultiSerial-win64-Setup.exe'
    $setup = Join-Path $out $name
    $sha = (Get-FileHash -LiteralPath $setup -Algorithm SHA256).Hash.ToLowerInvariant()
    # Use LF even on Windows so sha256sum on the release runner reads the exact filename.
    Set-Content -LiteralPath "$setup.sha256" -Value "$sha  $name`n" -Encoding Ascii -NoNewline
    Write-Output "$setup ($($files.Count) files)"
    Write-Output "SHA256 $sha"
} finally {
    $dir = Get-Item -LiteralPath $stage
    if ($dir.FullName -eq $stage -and $dir.Parent.FullName -eq $out -and
        $dir.Name -match '^payload-[0-9a-f]{32}$' -and !$dir.LinkType -and !$dir.Parent.LinkType) {
        Remove-Item -LiteralPath $dir.FullName -Recurse -Force
    }
}
