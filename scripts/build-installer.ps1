param(
    [string]$UsbipInstaller = (Join-Path $env:USERPROFILE 'Downloads\USBip-0.9.8.1-x64.exe'),
    [string]$Iscc = 'C:\Program Files (x86)\Inno Setup 6\ISCC.exe',
    [string]$MsysRoot = (Join-Path $PSScriptRoot '..\work\toolchains\msys64')
)
$ErrorActionPreference = 'Stop'
$projectRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$expectedHash = '38cad6d4432b52d5bb9409d9ad03b72fdffc4ada4cd3a48fbeca1a2752a8518a'
if (-not (Test-Path -LiteralPath $UsbipInstaller -PathType Leaf)) {
    throw "Official USBip installer not found: $UsbipInstaller. Supply -UsbipInstaller with USBip-0.9.8.1-x64.exe."
}
$actualHash = (Get-FileHash -LiteralPath $UsbipInstaller -Algorithm SHA256).Hash.ToLowerInvariant()
if ($actualHash -ne $expectedHash) {
    throw "USBip installer SHA256 mismatch. Expected $expectedHash; got $actualHash."
}
if (-not (Test-Path -LiteralPath $Iscc -PathType Leaf)) {
    throw "Inno Setup compiler not found: $Iscc. Supply -Iscc with ISCC.exe."
}
& (Join-Path $PSScriptRoot 'package.ps1') -MsysRoot $MsysRoot
$arguments = @(
    '/Qp',
    "/DProjectRoot=$projectRoot",
    "/DUsbipInstaller=$([IO.Path]::GetFullPath($UsbipInstaller))",
    (Join-Path $projectRoot 'installer\socat-vcom.iss')
)
& $Iscc @arguments
if ($LASTEXITCODE -ne 0) { throw "Inno Setup failed with exit code $LASTEXITCODE" }
$installer = Join-Path $projectRoot 'artifacts\socat-1.8.1.3-vcom-win64-setup.exe'
$hash = (Get-FileHash -LiteralPath $installer -Algorithm SHA256).Hash.ToLowerInvariant()
"$hash  $([IO.Path]::GetFileName($installer))" |
    Set-Content -LiteralPath "$installer.sha256" -Encoding ascii
Write-Output "Installer: $installer"
Write-Output "SHA256: $hash"
