# Keep verified copies for redistribution without modifying the Qt installation.
param([Parameter(Mandatory)][string]$Destination)
$ErrorActionPreference = 'Stop'
$dir = [IO.Directory]::CreateDirectory($ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Destination))
$manifest = Get-Content -LiteralPath (Join-Path $PSScriptRoot '..\docs\SOURCES.md.in') -Raw -Encoding UTF8
$archives = [regex]::Matches($manifest, '(?m)^\[(Qt Base|Qt Serial Port)\]\((https://download\.qt\.io/archive/qt/6\.8/6\.8\.3/submodules/qt(?:base|serialport)-everywhere-src-6\.8\.3\.tar\.xz)\)\s+SHA-256\s+([a-f0-9]{64})')
if ($archives.Count -ne 2 -or $archives[0].Groups[2].Value -eq $archives[1].Groups[2].Value) {
    throw 'Expected two distinct Qt 6.8.3 source archives and SHA-256 checksums.'
}
foreach ($entry in $archives) {
    $url = $entry.Groups[2].Value
    $hash = $entry.Groups[3].Value
    $path = Join-Path $dir.FullName ([IO.Path]::GetFileName($url))
    if (-not (Test-Path -LiteralPath $path)) {
        $partial = "$path.$([Guid]::NewGuid()).partial"
        try {
            Invoke-WebRequest -Uri $url -OutFile $partial -UseBasicParsing -TimeoutSec 300
            if ((Get-FileHash -LiteralPath $partial -Algorithm SHA256).Hash -ne $hash) { throw "Checksum mismatch for $url" }
            [IO.File]::Move($partial, $path)
        } finally {
            if ([IO.File]::Exists($partial)) { [IO.File]::Delete($partial) }
        }
    }
    if ((Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash -ne $hash) { throw "Unexpected local file, left untouched: $path" }
    Write-Output "Verified $path"
}
