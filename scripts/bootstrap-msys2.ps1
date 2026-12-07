param([string]$Root = (Join-Path $PSScriptRoot '..\work\toolchains'))
$ErrorActionPreference = 'Stop'
$projectRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$Root = [IO.Path]::GetFullPath($Root)
$downloads = Join-Path $projectRoot 'work\downloads'
New-Item -ItemType Directory -Force -Path $Root,$downloads | Out-Null
$archive = Join-Path $downloads 'msys2-base-x86_64.tar.xz'
$bash = Join-Path $Root 'msys64\usr\bin\bash.exe'
if (-not (Test-Path -LiteralPath $bash)) {
    $release = Invoke-RestMethod 'https://api.github.com/repos/msys2/msys2-installer/releases/latest'
    $asset = $release.assets | Where-Object name -eq 'msys2-base-x86_64-latest.tar.xz'
    if (-not $asset) { throw 'Official MSYS2 base archive was not found' }
    Invoke-WebRequest -Uri $asset.browser_download_url -OutFile $archive
    # GitHub publishes SHA-256 asset digests on supported releases.
    if ($asset.digest -and $asset.digest.StartsWith('sha256:')) {
        $actual = (Get-FileHash -Algorithm SHA256 -LiteralPath $archive).Hash.ToLowerInvariant()
        if ($actual -ne $asset.digest.Substring(7)) { throw 'MSYS2 archive digest mismatch' }
    }
    & tar.exe -xJf $archive -C $Root
    if ($LASTEXITCODE -ne 0) { throw 'MSYS2 extraction failed' }
}
$previousSystem = $env:MSYSTEM
try {
    $env:MSYSTEM = 'MSYS'
    & $bash -lc 'pacman -Syu --noconfirm'
    if ($LASTEXITCODE -ne 0) { throw 'MSYS2 update failed; rerun bootstrap after its runtime update' }
    & $bash -lc 'pacman -S --needed --noconfirm gcc make autoconf automake libtool tar patch libreadline-devel openssl-devel pkgconf'
    if ($LASTEXITCODE -ne 0) { throw 'MSYS2 compiler dependency installation failed' }
} finally {
    $env:MSYSTEM = $previousSystem
}
Write-Output "Toolchain ready at $Root\msys64. Existing C:\msys64 was not changed."
