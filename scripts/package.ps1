param([string]$MsysRoot = (Join-Path $PSScriptRoot '..\work\toolchains\msys64'))
$ErrorActionPreference = 'Stop'
$projectRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$source = $projectRoot
$dist = Join-Path $projectRoot 'dist'
New-Item -ItemType Directory -Force -Path $dist,(Join-Path $dist 'licenses') | Out-Null
Copy-Item -LiteralPath (Join-Path $source 'socat.exe') -Destination $dist -Force
foreach ($dll in @('msys-2.0.dll','msys-crypto-4.dll','msys-ssl-4.dll','msys-readline8.dll','msys-ncursesw6.dll')) {
    Copy-Item -LiteralPath (Join-Path $MsysRoot "usr\bin\$dll") -Destination $dist -Force
}
Copy-Item -LiteralPath (Join-Path $source 'COPYING') -Destination (Join-Path $dist 'licenses\socat-GPL-2.txt') -Force
Copy-Item -LiteralPath (Join-Path $source 'COPYING.OpenSSL') -Destination (Join-Path $dist 'licenses\socat-OpenSSL.txt') -Force
Copy-Item -LiteralPath (Join-Path $MsysRoot 'usr\share\doc\Cygwin\COPYING') -Destination (Join-Path $dist 'licenses\msys2-runtime-GPL.txt') -Force
Copy-Item -LiteralPath (Join-Path $MsysRoot 'usr\share\doc\Cygwin\CYGWIN_LICENSE') -Destination (Join-Path $dist 'licenses\msys2-runtime-exception.txt') -Force
Copy-Item -LiteralPath (Join-Path $projectRoot 'THIRD_PARTY_NOTICES.md') -Destination $dist -Force
Copy-Item -LiteralPath (Join-Path $projectRoot 'README.md') -Destination $dist -Force
Copy-Item -LiteralPath (Join-Path $projectRoot 'VERIFICATION.md') -Destination $dist -Force
$runtimeLicenses = Join-Path $MsysRoot 'usr\share\licenses'
foreach ($package in @('msys2-runtime','openssl','libopenssl','readline','libreadline','ncurses')) {
    $license = Join-Path $runtimeLicenses $package
    if (Test-Path -LiteralPath $license) {
        $target = Join-Path $dist "licenses\$package"
        New-Item -ItemType Directory -Force -Path $target | Out-Null
        Copy-Item -Path (Join-Path $license '*') -Destination $target -Recurse -Force
    }
}
Get-ChildItem -LiteralPath $dist -File | Where-Object Name -ne 'SHA256SUMS.txt' | Get-FileHash -Algorithm SHA256 |
    ForEach-Object { '{0}  {1}' -f $_.Hash.ToLowerInvariant(),[IO.Path]::GetFileName($_.Path) } |
    Set-Content -LiteralPath (Join-Path $dist 'SHA256SUMS.txt')
Write-Output "Packaged socat at $dist\socat.exe"
