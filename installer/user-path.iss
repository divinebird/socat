{ Per-user PATH handling shared with the isolated installer test harness. }
#ifndef PathEnvironmentKey
  #define PathEnvironmentKey "Environment"
#endif
#ifndef PathOwnershipKey
  #define PathOwnershipKey "Software\SocatVCOM\Installer"
#endif

const
  UserPathKey = '{#PathEnvironmentKey}';
  UserPathStateKey = '{#PathOwnershipKey}';
  PathRegString = 1;
  PathRegExpandString = 2;

function PathRegGetValue(Root: THandle; SubKey, ValueName: String; Flags: Cardinal;
  var ValueType: Cardinal; Data: THandle; var Size: Cardinal): Longint;
  external 'RegGetValueW@advapi32.dll stdcall';
function PathExpandEnvironment(Source, Target: String; Size: Cardinal): Cardinal;
  external 'ExpandEnvironmentStringsW@kernel32.dll stdcall';

procedure ReadUserPath(var Value: String; var ValueType: Cardinal; var Exists: Boolean);
var
  Size: Cardinal;
  Error: Longint;
begin
  Exists := RegValueExists(HKCU, UserPathKey, 'Path');
  Value := '';
  ValueType := PathRegExpandString;
  if not Exists then exit;
  Size := 0;
  Error := PathRegGetValue(HKCU, UserPathKey, 'Path', $10000006,
    ValueType, 0, Size);
  if (Error <> 0) or not RegQueryStringValue(HKCU, UserPathKey, 'Path', Value) then
    RaiseException('Cannot read the current user PATH: ' + SysErrorMessage(Error));
end;

function WriteUserPath(Value: String; ValueType: Cardinal): Boolean;
begin
  if ValueType = PathRegString then
    Result := RegWriteStringValue(HKCU, UserPathKey, 'Path', Value)
  else
    Result := RegWriteExpandStringValue(HKCU, UserPathKey, 'Path', Value);
end;

function NormalizePathDirectory(Value: String; ExpandVariables: Boolean): String;
var
  Buffer: String;
  Needed, Written: Cardinal;
begin
  Value := RemoveQuotes(Trim(Value));
  if ExpandVariables then begin
    Needed := PathExpandEnvironment(Value, '', 0);
    if Needed > 0 then begin
      SetLength(Buffer, Needed);
      Written := PathExpandEnvironment(Value, Buffer, Needed);
      if (Written > 0) and (Written <= Needed) then
        Value := Copy(Buffer, 1, Written - 1);
    end;
  end;
  Value := RemoveQuotes(Trim(Value));
  StringChangeEx(Value, '/', '\', True);
  while (Length(Value) > 3) and (Value[Length(Value)] = '\') do
    Delete(Value, Length(Value), 1);
  Result := Value;
end;

function UserPathContainsDirectory(Value, Directory: String; ValueType: Cardinal): Boolean;
var
  First, Last: Integer;
  Entry, Target: String;
begin
  Result := False;
  Target := NormalizePathDirectory(Directory, False);
  First := 1;
  while First <= Length(Value) do begin
    Last := First;
    while (Last <= Length(Value)) and (Value[Last] <> ';') do Last := Last + 1;
    Entry := Copy(Value, First, Last - First);
    if CompareText(NormalizePathDirectory(Entry, ValueType = PathRegExpandString), Target) = 0 then begin
      Result := True;
      exit;
    end;
    First := Last + 1;
  end;
end;

function FindOwnedPathEntry(Value, OwnedEntry: String; var First, Count: Integer): Boolean;
var
  Last: Integer;
begin
  First := 1;
  Result := False;
  while First <= Length(Value) do begin
    Last := First;
    while (Last <= Length(Value)) and (Value[Last] <> ';') do Last := Last + 1;
    Count := Last - First;
    { Ownership is exact: do not remove an equivalent entry edited by the user. }
    if Copy(Value, First, Count) = OwnedEntry then begin
      Result := True;
      exit;
    end;
    First := Last + 1;
  end;
end;

procedure ClearUserPathOwnership();
begin
  RegDeleteValue(HKCU, UserPathStateKey, 'AddedPath');
  RegDeleteValue(HKCU, UserPathStateKey, 'CreatedPathValue');
  RegDeleteKeyIfEmpty(HKCU, UserPathStateKey);
end;

procedure RemoveOwnedUserPathEntry();
var
  OwnedEntry, Value: String;
  ValueType, CreatedValue: Cardinal;
  Exists, Written: Boolean;
  First, Count: Integer;
begin
  if not RegQueryStringValue(HKCU, UserPathStateKey, 'AddedPath', OwnedEntry) then exit;
  ReadUserPath(Value, ValueType, Exists);
  if Exists and FindOwnedPathEntry(Value, OwnedEntry, First, Count) then begin
    if First > 1 then
      Delete(Value, First - 1, Count + 1)
    else if Count < Length(Value) then
      Delete(Value, First, Count + 1)
    else
      Value := '';
    CreatedValue := 0;
    RegQueryDWordValue(HKCU, UserPathStateKey, 'CreatedPathValue', CreatedValue);
    if (Value = '') and (CreatedValue = 1) then
      Written := RegDeleteValue(HKCU, UserPathKey, 'Path')
    else
      Written := WriteUserPath(Value, ValueType);
    if not Written then
      RaiseException('Cannot remove the socat directory from the current user PATH.');
    Log('Removed the installer-owned user PATH entry: ' + OwnedEntry);
  end;
  ClearUserPathOwnership();
end;

procedure AddAppToUserPath();
var
  Directory, OwnedEntry, Value: String;
  ValueType: Cardinal;
  Exists: Boolean;
  First, Count: Integer;
begin
  Directory := ExpandConstant('{app}');
  ReadUserPath(Value, ValueType, Exists);
  if RegQueryStringValue(HKCU, UserPathStateKey, 'AddedPath', OwnedEntry) then begin
    if (CompareText(NormalizePathDirectory(OwnedEntry, False),
        NormalizePathDirectory(Directory, False)) = 0) and
        FindOwnedPathEntry(Value, OwnedEntry, First, Count) then begin
      Log('The installer-owned socat directory is already on the user PATH.');
      exit;
    end;
    { Handles a changed install directory without claiming a pre-existing entry. }
    RemoveOwnedUserPathEntry();
    ReadUserPath(Value, ValueType, Exists);
  end;
  if UserPathContainsDirectory(Value, Directory, ValueType) then begin
    Log('An equivalent user PATH entry already exists; leaving it unowned.');
    exit;
  end;
  if not RegWriteStringValue(HKCU, UserPathStateKey, 'AddedPath', Directory) or
      not RegWriteDWordValue(HKCU, UserPathStateKey, 'CreatedPathValue', Ord(not Exists)) then begin
    ClearUserPathOwnership();
    RaiseException('Cannot record ownership of the socat user PATH entry.');
  end;
  if Value = '' then Value := Directory else Value := Value + ';' + Directory;
  if not WriteUserPath(Value, ValueType) then begin
    ClearUserPathOwnership();
    RaiseException('Cannot add the socat directory to the current user PATH.');
  end;
  Log('Added socat to the current user PATH: ' + Directory);
end;

procedure RemoveAppFromUserPath();
var
  OwnedEntry: String;
begin
  if not RegQueryStringValue(HKCU, UserPathStateKey, 'AddedPath', OwnedEntry) then exit;
  if CompareText(NormalizePathDirectory(OwnedEntry, False),
      NormalizePathDirectory(ExpandConstant('{app}'), False)) <> 0 then begin
    Log('Keeping the user PATH entry owned by another installation directory.');
    exit;
  end;
  RemoveOwnedUserPathEntry();
end;
