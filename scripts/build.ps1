param([string]$MsysRoot = (Join-Path $PSScriptRoot '..\work\toolchains\msys64'))
$ErrorActionPreference = 'Stop'
$projectRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$MsysRoot = [IO.Path]::GetFullPath($MsysRoot)
$bash = Join-Path $MsysRoot 'usr\bin\bash.exe'
if (-not (Test-Path -LiteralPath $bash)) {
    throw "MSYS2 root not found: $MsysRoot. Run scripts\bootstrap-msys2.ps1 first, or pass -MsysRoot."
}
$previousSystem = $env:MSYSTEM
$previousPath = $env:PATH
try {
    $env:MSYSTEM = 'MSYS'
    $env:PATH = (Join-Path $MsysRoot 'usr\bin') + ';' + $previousPath
    & $bash -l ((Join-Path $PSScriptRoot 'build-msys.sh').Replace('\','/')) ($projectRoot.Replace('\','/'))
    if ($LASTEXITCODE -ne 0) { throw "Build failed; see work\logs\build-vcom.log and configure.log" }
} finally {
    $env:MSYSTEM = $previousSystem
    $env:PATH = $previousPath
}
