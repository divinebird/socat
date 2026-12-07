; Build with scripts/build-installer.ps1. The USBip payload is unmodified.
#ifndef ProjectRoot
  #define ProjectRoot ".."
#endif
#ifndef UsbipInstaller
  #define UsbipInstaller ProjectRoot + "\work\downloads\USBip-0.9.8.1-x64.exe"
#endif
#define AppVersion "1.8.1.3"
#define UsbipVersion "0.9.8.1"

[Setup]
AppId={{4202BA72-A2C1-4429-85CD-A89879143BF7}
AppName=Socat with virtual COM support
AppVersion={#AppVersion}
AppVerName=Socat {#AppVersion} with virtual COM support (experimental)
VersionInfoVersion={#AppVersion}
AppPublisher=Socat VCOM experimental build
DefaultDirName={localappdata}\Programs\SocatVCOM
DefaultGroupName=Socat VCOM
PrivilegesRequired=lowest
ArchitecturesAllowed=x64os
ArchitecturesInstallIn64BitMode=x64os
MinVersion=10.0.18362
OutputDir={#ProjectRoot}\artifacts
OutputBaseFilename=socat-{#AppVersion}-vcom-win64-setup
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
DisableWelcomePage=no
LicenseFile={#ProjectRoot}\COPYING
InfoBeforeFile={#ProjectRoot}\installer\install-info.txt
UninstallDisplayName=Socat {#AppVersion} with virtual COM support
CloseApplications=yes
CloseApplicationsFilter=socat.exe
RestartApplications=no
SetupLogging=yes
ChangesEnvironment=yes

[Files]
; Extracted only if the prerequisite is missing. Keep before the solid payload.
Source: "{#UsbipInstaller}"; DestName: "USBip-0.9.8.1-x64.exe"; Flags: dontcopy nocompression
Source: "{#ProjectRoot}\dist\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#ProjectRoot}\installer\QUICKSTART.txt"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#ProjectRoot}\installer\socat-shell.cmd"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{group}\Socat Command Prompt"; Filename: "{cmd}"; Parameters: "/K """"{app}\socat-shell.cmd"""""; WorkingDir: "{app}"
Name: "{group}\Quick start"; Filename: "{sys}\notepad.exe"; Parameters: """{app}\QUICKSTART.txt"""; WorkingDir: "{app}"
Name: "{group}\Uninstall Socat VCOM"; Filename: "{uninstallexe}"

[Code]
#include "user-path.iss"

const
  UsbipServiceKey = 'SYSTEM\CurrentControlSet\Services\usbip2_ude';
  UsbipUninstallKey = 'SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\{199505b0-b93d-4521-a8c7-897818e0205a}_is1';
  UsbipPayload = 'USBip-0.9.8.1-x64.exe';
  UsbipSHA256 = '38cad6d4432b52d5bb9409d9ad03b72fdffc4ada4cd3a48fbeca1a2752a8518a';
var
  DriverRestartRequired: Boolean;

function UsbipDriverPresent(): Boolean;
var
  DriverPath: String;
begin
  Result := False;
  if not RegQueryStringValue(HKLM64, UsbipServiceKey, 'ImagePath', DriverPath) then
    exit;
  DriverPath := RemoveQuotes(DriverPath);
  if CompareText(Copy(DriverPath, 1, 11), '\SystemRoot') = 0 then
    DriverPath := ExpandConstant('{win}') + Copy(DriverPath, 12, Length(DriverPath))
  else if CompareText(Copy(DriverPath, 1, 12), '%SystemRoot%') = 0 then
    DriverPath := ExpandConstant('{win}') + Copy(DriverPath, 13, Length(DriverPath));
  if Copy(DriverPath, 1, 4) = '\??\' then
    Delete(DriverPath, 1, 4);
  Result := FileExists(DriverPath);
  Log('USBip controller driver path: ' + DriverPath + '; present=' + IntToStr(Ord(Result)));
end;

function UsbipInstalledVersion(): String;
begin
  if not RegQueryStringValue(HKLM64, UsbipUninstallKey, 'DisplayVersion', Result) then
    Result := 'unknown';
end;

function UpdateReadyMemo(Space, NewLine, MemoUserInfoInfo, MemoDirInfo,
  MemoTypeInfo, MemoComponentsInfo, MemoGroupInfo, MemoTasksInfo: String): String;
var
  DriverInfo: String;
begin
  if UsbipDriverPresent() then
    DriverInfo := 'USBip controller driver is already present (package version ' +
      UsbipInstalledVersion() + '). Setup will keep this installation.'
  else
    DriverInfo := 'Setup will install the bundled USBip {#UsbipVersion} controller driver. ' +
      'Windows will ask for administrator permission. A restart may be needed.';
  Result := MemoDirInfo + NewLine + NewLine + MemoGroupInfo + NewLine + NewLine + DriverInfo;
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  PayloadPath, Parameters, ExistingVersion: String;
  ExitCode: Integer;
begin
  Result := '';
  if UsbipDriverPresent() then begin
    Log('USBip prerequisite already installed; skipping bundled installer. Package version: ' +
      UsbipInstalledVersion());
    exit;
  end;
  ExistingVersion := UsbipInstalledVersion();
  if (ExistingVersion <> 'unknown') and (ExistingVersion <> '{#UsbipVersion}') then begin
    Result := 'USBip ' + ExistingVersion + ' is registered, but its controller driver is missing. ' +
      'Repair that installation before continuing. Setup will not replace another USBip version.';
    exit;
  end;
  ExtractTemporaryFile(UsbipPayload);
  PayloadPath := ExpandConstant('{tmp}\') + UsbipPayload;
  if CompareText(GetSHA256OfFile(PayloadPath), UsbipSHA256) <> 0 then begin
    Result := 'The bundled USBip installer failed its integrity check.';
    exit;
  end;
  Parameters := '/SP- /VERYSILENT /SUPPRESSMSGBOXES /NORESTART /RESTARTEXITCODE=3010 ' +
    '/TYPE=compact /COMPONENTS="main,client" /TASKS="vcredist" ' +
    '/LOG="' + ExpandConstant('{tmp}\socat-usbip-setup.log') + '"';
  Log('Installing bundled official USBip {#UsbipVersion}; requesting elevation.');
  if not ShellExec('runas', PayloadPath, Parameters, '', SW_SHOWNORMAL,
    ewWaitUntilTerminated, ExitCode) then begin
    Result := 'USBip driver installation could not start: ' + SysErrorMessage(ExitCode) +
      ' Administrator permission is required to install the driver.';
    exit;
  end;
  if (ExitCode <> 0) and (ExitCode <> 3010) then begin
    Result := 'USBip driver installation failed (exit code ' + IntToStr(ExitCode) + '). ' +
      'See ' + ExpandConstant('{tmp}\socat-usbip-setup.log') + ' for details.';
    exit;
  end;
  DriverRestartRequired := ExitCode = 3010;
  if not UsbipDriverPresent() then
    Result := 'USBip setup finished, but its controller driver is not installed. ' +
      'Restart Windows if requested, then run this installer again.';
end;

function NeedRestart(): Boolean;
begin
  Result := DriverRestartRequired;
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep = ssPostInstall then AddAppToUserPath();
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep = usUninstall then RemoveAppFromUserPath();
end;
