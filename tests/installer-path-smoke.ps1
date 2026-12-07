param(
    [string]$Iscc = 'C:\Program Files (x86)\Inno Setup 6\ISCC.exe'
)
$ErrorActionPreference = 'Stop'
$projectRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$testRoot = Join-Path $projectRoot 'work\installer-path-tests'
$logRoot = Join-Path $projectRoot 'work\logs'
$script:installDir = Join-Path $testRoot 'Socat Path Harness'
$script:setupFile = Join-Path $testRoot 'installer-path-harness.exe'
$script:caseNumber = 0
$script:caseName = ''
$script:privateRoot = 'Software\SocatVCOMPathTest'
$script:environmentKey = "$script:privateRoot\Environment"
$script:results = [Collections.Generic.List[object]]::new()
New-Item -ItemType Directory -Force -Path $testRoot,$logRoot | Out-Null

function Read-PathValue([string]$KeyPath) {
    $key = [Microsoft.Win32.Registry]::CurrentUser.OpenSubKey($KeyPath, $false)
    try {
        if (-not $key -or -not ($key.GetValueNames() -icontains 'Path')) {
            return [pscustomobject]@{ Exists = $false; Value = ''; Kind = '' }
        }
        return [pscustomobject]@{
            Exists = $true
            Value = [string]$key.GetValue('Path', '', [Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames)
            Kind = $key.GetValueKind('Path').ToString()
        }
    } finally { if ($key) { $key.Dispose() } }
}

function Assert-True([bool]$Condition, [string]$Message) {
    if (-not $Condition) { throw $Message }
}

function Assert-PathValue([string]$Expected, [string]$Kind) {
    $actual = Read-PathValue $script:environmentKey
    Assert-True $actual.Exists 'Missing PATH value: installer did not add its directory.'
    Assert-True ($actual.Value -ceq $Expected) "PATH raw value differs in case '$script:caseName'."
    Assert-True ($actual.Kind -eq $Kind) "PATH registry type differs in case '$script:caseName'."
}

function Set-PrivatePath([string]$Value, [string]$Kind = 'ExpandString') {
    $key = [Microsoft.Win32.Registry]::CurrentUser.CreateSubKey($script:environmentKey)
    try { $key.SetValue('Path', $Value, [Microsoft.Win32.RegistryValueKind]::$Kind) }
    finally { $key.Dispose() }
}

function Clear-PrivateState {
    # This fixed private test subtree never includes HKCU\Environment.
    Assert-True ($script:privateRoot -ceq 'Software\SocatVCOMPathTest') 'Unexpected private registry target.'
    [Microsoft.Win32.Registry]::CurrentUser.DeleteSubKeyTree($script:privateRoot, $false)
}

function Install-Harness {
    $log = Join-Path $logRoot "installer-path-$script:caseNumber-install.log"
    $process = Start-Process -FilePath $script:setupFile -ArgumentList @(
        '/SP-', '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART', '/NOICONS',
        "/DIR=`"$script:installDir`"", "/LOG=`"$log`""
    ) -WindowStyle Hidden -Wait -PassThru
    Assert-True ($process.ExitCode -eq 0) "PATH harness install failed: exit $($process.ExitCode); see $log"
}

function Uninstall-Harness([string]$Directory = $script:installDir) {
    $uninstaller = Join-Path $Directory 'unins000.exe'
    if (Test-Path -LiteralPath $uninstaller) {
        $log = Join-Path $logRoot "installer-path-$script:caseNumber-uninstall.log"
        $process = Start-Process -FilePath $uninstaller -ArgumentList @(
            '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART', "/LOG=`"$log`""
        ) -WindowStyle Hidden -Wait -PassThru
        Assert-True ($process.ExitCode -eq 0) "PATH harness uninstall failed: exit $($process.ExitCode); see $log"
    }
}

function Run-Case([string]$Name, [scriptblock]$Body) {
    $script:caseNumber++
    $script:caseName = $Name
    Uninstall-Harness
    Clear-PrivateState
    try {
        & $Body
        $script:results.Add([pscustomobject]@{ Name = $Name; Passed = $true })
        Write-Output "PASS: $Name"
    } finally { Uninstall-Harness }
}

$beforeRealPath = Read-PathValue 'Environment'
$oldTestVariable = [Environment]::GetEnvironmentVariable('SOCAT_VCOM_PATH_TEST_DIR', 'Process')
try {
    & $Iscc /Qp (Join-Path $PSScriptRoot 'installer-path-harness.iss') *> (Join-Path $logRoot 'installer-path-harness-build.log')
    if ($LASTEXITCODE -ne 0) {
        Get-Content -LiteralPath (Join-Path $logRoot 'installer-path-harness-build.log') -Tail 25
        throw "PATH harness compiler failed with exit code $LASTEXITCODE"
    }

    Run-Case 'missing PATH created and removed' {
        Install-Harness
        Assert-PathValue $script:installDir 'ExpandString'
        Uninstall-Harness
        Assert-True (-not (Read-PathValue $script:environmentKey).Exists) 'Installer-created PATH value was not removed.'
    }

    Run-Case 'preexisting empty REG_SZ preserved' {
        Set-PrivatePath '' 'String'
        Install-Harness
        Assert-PathValue $script:installDir 'String'
        Uninstall-Harness
        Assert-PathValue '' 'String'
    }

    foreach ($kind in @('String','ExpandString')) {
        $script:testKind = $kind
        Run-Case "raw $kind preserved across reinstall and uninstall" {
            $original = '%SystemRoot%\System32;C:\Existing Bin;;'
            Set-PrivatePath $original $script:testKind
            Install-Harness
            $first = Read-PathValue $script:environmentKey
            Assert-True ($first.Value.StartsWith($original, [StringComparison]::Ordinal)) 'Existing raw PATH prefix was modified.'
            Assert-True ($first.Value.EndsWith($script:installDir, [StringComparison]::OrdinalIgnoreCase)) 'Installed directory missing from PATH.'
            Assert-True ($first.Kind -eq $script:testKind) 'PATH registry type changed on install.'
            Install-Harness
            Assert-PathValue $first.Value $script:testKind
            Uninstall-Harness
            Assert-PathValue $original $script:testKind
        }
    }

    $equivalents = @(
        @{ Name = 'quoted'; Token = '"' + $script:installDir + '"' },
        @{ Name = 'case and trailing slash'; Token = $script:installDir.ToLowerInvariant() + '\' },
        @{ Name = 'environment variable'; Token = '%SOCAT_VCOM_PATH_TEST_DIR%' }
    )
    [Environment]::SetEnvironmentVariable('SOCAT_VCOM_PATH_TEST_DIR', $script:installDir, 'Process')
    foreach ($equivalent in $equivalents) {
        $script:equivalentToken = $equivalent.Token
        Run-Case "preexisting $($equivalent.Name) entry stays unowned" {
            $original = 'C:\Before;' + $script:equivalentToken + ';C:\After'
            Set-PrivatePath $original 'ExpandString'
            Install-Harness
            Assert-PathValue $original 'ExpandString'
            Uninstall-Harness
            Assert-PathValue $original 'ExpandString'
        }
    }

    Run-Case 'later user additions survive uninstall' {
        $original = 'C:\Before;%SystemRoot%\System32'
        Set-PrivatePath $original 'ExpandString'
        Install-Harness
        $installed = Read-PathValue $script:environmentKey
        Set-PrivatePath ($installed.Value + ';C:\Added Later') 'ExpandString'
        Uninstall-Harness
        Assert-PathValue ($original + ';C:\Added Later') 'ExpandString'
    }


    Run-Case 'user-edited equivalent entry survives uninstall and drops ownership' {
        $original = 'C:\Before;C:\After'
        Set-PrivatePath $original 'ExpandString'
        Install-Harness
        $edited = $original + ';%SOCAT_VCOM_PATH_TEST_DIR%'
        Set-PrivatePath $edited 'ExpandString'
        Uninstall-Harness
        Assert-PathValue $edited 'ExpandString'
        $state = [Microsoft.Win32.Registry]::CurrentUser.OpenSubKey("$script:privateRoot\State", $false)
        try {
            Assert-True (-not $state -or -not ($state.GetValueNames() -icontains 'AddedPath')) 'Ownership of the user-edited PATH entry was retained.'
        } finally { if ($state) { $state.Dispose() } }
    }

    Run-Case 'changed directory migrates ownership and old uninstaller preserves new entry' {
        $dirA = $script:installDir
        $dirB = Join-Path $testRoot 'Socat Path Harness Moved'
        $original = 'C:\Before;' + $dirA + '\tools;C:\After'
        try {
            Set-PrivatePath $original 'ExpandString'
            Install-Harness
            Assert-PathValue ($original + ';' + $dirA) 'ExpandString'
            $script:installDir = $dirB
            Install-Harness
            Assert-PathValue ($original + ';' + $dirB) 'ExpandString'
            Assert-True (Test-Path -LiteralPath (Join-Path $dirA 'unins000.exe')) 'Expected old directory uninstaller is missing; old-uninstaller guard was not exercised.'
            Uninstall-Harness $dirA
            Assert-PathValue ($original + ';' + $dirB) 'ExpandString'
            Uninstall-Harness $dirB
            Assert-PathValue $original 'ExpandString'
        } finally {
            try { Uninstall-Harness $dirB }
            finally {
                $script:installDir = $dirA
                Uninstall-Harness $dirA
            }
        }
    }
} finally {
    try { Uninstall-Harness }
    finally {
        [Environment]::SetEnvironmentVariable('SOCAT_VCOM_PATH_TEST_DIR', $oldTestVariable, 'Process')
        Clear-PrivateState
        $afterRealPath = Read-PathValue 'Environment'
        Assert-True ($beforeRealPath.Exists -eq $afterRealPath.Exists -and
            $beforeRealPath.Kind -ceq $afterRealPath.Kind -and
            $beforeRealPath.Value -ceq $afterRealPath.Value) 'The real user PATH changed during the private-registry harness test.'
        $script:results | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $logRoot 'installer-path-results.json')
    }
}
Write-Output "All $($script:results.Count) installer PATH cases passed; real user PATH unchanged."
