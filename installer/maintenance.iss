var
  PurgeProfile, PurgeIncomplete: Boolean;

type
  TFileAttributeTag = record
    Attributes, ReparseTag: Cardinal;
  end;

function CreateFileW(Path: String; Access, Sharing: Cardinal; Security: LongWord;
  Creation, Flags: Cardinal; Template: LongWord): LongInt; external 'CreateFileW@kernel32.dll stdcall';
function CloseHandle(FileHandle: LongInt): Boolean; external 'CloseHandle@kernel32.dll stdcall';
function GetFileInformationByHandleEx(FileHandle: LongInt; Kind: Integer;
  var Info: TFileAttributeTag; Size: Cardinal): Boolean; external 'GetFileInformationByHandleEx@kernel32.dll stdcall';
function GetFinalPathNameByHandleW(FileHandle: LongInt; Buffer: String; Size, Flags: Cardinal): Cardinal;
  external 'GetFinalPathNameByHandleW@kernel32.dll stdcall';
function ReadFile(FileHandle: LongInt; Buffer: AnsiString; Size: Cardinal; var Read: Cardinal;
  Overlapped: LongWord): Boolean; external 'ReadFile@kernel32.dll stdcall';
function SetFileInformationByHandle(FileHandle: LongInt; Kind: Integer; var Info: Byte; Size: Cardinal): Boolean;
  external 'SetFileInformationByHandle@kernel32.dll stdcall';
function GetFileAttributesW(Path: String): Cardinal; external 'GetFileAttributesW@kernel32.dll stdcall';

function LocalUninstallPath(Path: String): Boolean;
begin
  Result := (Length(Path) >= 3) and (Copy(Path,2,2) = ':\') and
    (Pos(':',Copy(Path,3,Length(Path))) = 0) and (GetDriveTypeW(Copy(Path,1,3)) in [2,3]);
end;

function SafeUninstallParents(Path: String): Boolean;
var
  I: Integer;
  Attributes: Cardinal;
begin
  Result := False;
  if not LocalUninstallPath(Path) then Exit;
  for I := 4 to Length(Path) do
    if Path[I] = '\' then begin
      Attributes := GetFileAttributesW(Copy(Path,1,I-1));
      if (Attributes and $410) <> $10 then Exit;
    end;
  Result := True;
end;

function OpenUninstallPath(Path: String; Access: Cardinal; Directory: Boolean): LongInt;
var
  Attributes: TFileAttributeTag;
  Actual: String;
  Count, ExpectedType: Cardinal;
begin
  Result := -1;
  if not LocalUninstallPath(Path) then Exit;
  Path := RemoveBackslashUnlessRoot(ExpandFileName(Path));
  if not SafeUninstallParents(Path) then Exit;
  { Open the object itself and compare its resolved name, including its parent directories. }
  Result := CreateFileW(Path, Access, 1, 0, 3, $02200000, 0);
  if Result = -1 then Exit;
  ExpectedType := 0;
  if Directory then ExpectedType := $10;
  SetLength(Actual,32768);
  Count := GetFinalPathNameByHandleW(Result,Actual,Length(Actual),0);
  if (not GetFileInformationByHandleEx(Result,9,Attributes,SizeOf(Attributes))) or
     ((Attributes.Attributes and $410) <> ExpectedType) or
     (Count = 0) or (Count >= Length(Actual)) or (CompareText(Copy(Actual,1,Count), '\\?\' + Path) <> 0) then begin
    CloseHandle(Result);
    Result := -1;
  end;
end;

procedure DeleteProfileObject(Path: String; Journal, Directory: Boolean);
var
  FileHandle: LongInt;
  ReadCount, Access: Cardinal;
  Disposition: Byte;
  Header, Signature: AnsiString;
begin
  if not LocalUninstallPath(Path) then Exit;
  Path := RemoveBackslashUnlessRoot(ExpandFileName(Path));
  if not SafeUninstallParents(Path) then Exit;
  Access := $10000 or $80;
  if Journal then Access := Access or $80000000;
  FileHandle := OpenUninstallPath(Path,Access,Directory);
  if FileHandle = -1 then begin
    if (not Directory) and FileExists(Path) then PurgeIncomplete := True;
    Exit;
  end;
  try
    if Journal then begin
      Signature := 'Clipboard Saver diagnostic journal' + #13#10;
      SetLength(Header,Length(Signature));
      if (not ReadFile(FileHandle,Header,Length(Header),ReadCount,0)) or
         (ReadCount <> Length(Signature)) or (Header <> Signature) then Exit;
    end;
    Disposition := 1;
    if (not SetFileInformationByHandle(FileHandle,4,Disposition,1)) and (not Directory) then
      PurgeIncomplete := True;
  finally
    CloseHandle(FileHandle);
  end;
end;

procedure DeleteProfileLogs(Folder: String);
var
  I: Integer;
begin
  if not LocalUninstallPath(Folder) then Exit;
  Folder := AddBackslash(Folder);
  DeleteProfileObject(Folder+'ClipboardSaver.log',True,False);
  for I := 1 to 4 do DeleteProfileObject(Folder+'ClipboardSaver.'+IntToStr(I)+'.log',True,False);
end;

procedure DeleteAppProfile;
var
  Config, Folder, CustomLogs, DefaultLogs: String;
  ConfigHandle: LongInt;
begin
  Config := ConfigFile;
  Folder := AddBackslash(ExtractFileDir(Config));
  DefaultLogs := Folder+'logs';
  ConfigHandle := OpenUninstallPath(Config,$80000000,False);
  if ConfigHandle <> -1 then begin
    try
      CustomLogs := GetIniString('ClipboardSaver','logFolder','',Config);
    finally
      CloseHandle(ConfigHandle);
    end;
  end;
  DeleteProfileLogs(DefaultLogs);
  if CustomLogs <> '' then DeleteProfileLogs(CustomLogs);
  DeleteProfileObject(Config,False,False);
  DeleteProfileObject(Folder+'Favorites.txt',False,False);
  DeleteProfileObject(Folder+'SavedIndex.tsv',False,False);
  { Deleting a directory by handle succeeds only when it is empty. }
  DeleteProfileObject(DefaultLogs,False,True);
  DeleteProfileObject(ExtractFileDir(Config),False,True);
  if PurgeIncomplete then Log('Some Clipboard Saver data could not be safely removed.');
end;

function InitializeUninstall: Boolean;
var
  Mode: String;
  Selection: Integer;
begin
  Result := False;
  Mode := Lowercase(ExpandConstant('{param:MODE|}'));
#ifdef MaintenanceFixture
  if (Mode <> 'keep-settings') and (Mode <> 'purge') then
    Mode := ExpandConstant('{param:QASELECTION|}');
  if ExpandConstant('{param:QACONFIRM|}') = 'no' then Exit;
#endif
  if (Mode <> 'keep-settings') and (Mode <> 'purge') and (not UninstallSilent) then begin
    Selection := TaskDialogMsgBox(CustomMessage('UninstallChoice'),CustomMessage('UninstallChoiceInfo'),mbConfirmation,
      MB_YESNOCANCEL,[CustomMessage('UninstallKeep'),CustomMessage('UninstallPurge')],0);
    if (Selection <> IDYES) and (Selection <> IDNO) then Exit;
    if Selection = IDNO then Mode := 'purge';
  end;
  PurgeProfile := Mode = 'purge';
  if PurgeProfile then begin
#ifdef MaintenanceFixture
    if ExpandConstant('{param:QACONFIRM|}') = 'yes' then begin
      Result := True;
      Exit;
    end;
#endif
    if UninstallSilent then begin
      Log('Ignored a complete uninstall request without interactive confirmation.');
      SuppressibleMsgBox(CustomMessage('UninstallPurgeSilent'),mbError,MB_OK,IDOK);
      Exit;
    end;
    if MsgBox(CustomMessage('UninstallPurgeConfirm'),mbConfirmation,MB_YESNO or MB_DEFBUTTON2) <> IDYES then Exit;
  end;
  Result := True;
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  Existing, AppExe: String;
  Code: Integer;
begin
  if (CurUninstallStep = usDone) and PurgeIncomplete then
    SuppressibleMsgBox(CustomMessage('UninstallPurgeIncomplete'),mbInformation,MB_OK,IDOK);
  if CurUninstallStep = usPostUninstall then begin
    if PurgeProfile then DeleteAppProfile;
    if RegQueryStringValue(HKCU,RunKey,RunValue,Existing) and (CompareText(Existing,StartupCommand) = 0) then
      RegDeleteValue(HKCU,RunKey,RunValue);
  end;
  if CurUninstallStep <> usUninstall then Exit;
  AppExe := ExpandConstant('{app}\ClipboardSaver.exe');
#if !defined(TestBuild) || defined(RestartFixture) || defined(MaintenanceFixture)
  if (FindWindowByClassName(AppWindowClass) <> 0) and
     ((not Exec(AppExe,'--shutdown "'+AppExe+'"','',SW_HIDE,ewWaitUntilTerminated,Code)) or
      (Code <> 0) or (FindWindowByClassName(AppWindowClass) <> 0)) then
    RaiseException(CustomMessage('CloseFirst'));
#endif
#if !defined(TestBuild) || defined(MaintenanceFixture)
  if FileExists(AppExe) and ((not Exec(AppExe,'--clean-temporary','',SW_HIDE,ewWaitUntilTerminated,Code)) or (Code <> 0)) then
    Log('Clipboard Saver temporary-file cleanup did not complete.');
#endif
end;
