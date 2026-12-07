#define PathEnvironmentKey "Software\SocatVCOMPathTest\Environment"
#define PathOwnershipKey "Software\SocatVCOMPathTest\State"
#define PathHelper AddBackslash(SourcePath) + "..\installer\user-path.iss"

[Setup]
AppId={{752AF39A-6CF8-42F4-A9C4-8E0C712797AE}
AppName=Socat PATH Test Harness
AppVersion=1.0
DefaultDirName={localappdata}\Programs\SocatVCOMPathHarness
PrivilegesRequired=lowest
ArchitecturesAllowed=x64os
ArchitecturesInstallIn64BitMode=x64os
OutputDir=..\work\installer-path-tests
OutputBaseFilename=installer-path-harness
UninstallDisplayName=Socat PATH Test Harness
DisableProgramGroupPage=yes
UsePreviousAppDir=no
ChangesEnvironment=no
SetupLogging=yes

[Code]
#if FileExists(PathHelper)
  #include PathHelper
  #define HasPathHelper
#endif

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep = ssPostInstall then begin
#ifdef HasPathHelper
    AddAppToUserPath();
#endif
  end;
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep = usUninstall then begin
#ifdef HasPathHelper
    RemoveAppFromUserPath();
#endif
  end;
end;
