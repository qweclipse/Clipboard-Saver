#ifndef AppVersion
  #error Supply AppVersion from VERSION using scripts/package-release.ps1.
#endif
#ifndef AppExe
  #error Supply AppExe from the x64 Release build.
#endif
#ifndef OutputFolder
  #define OutputFolder "..\dist"
#endif
#if defined(MaintenanceFixture) && !defined(TestBuild)
  #error MaintenanceFixture requires an isolated TestBuild.
#endif
#ifdef TestBuild
  #define SetupId "{{3C678226-C40E-475C-AD29-7DBC516440E5}"
#else
  #define SetupId "{{388FD0FE-99C6-4F25-9A5E-37643D445E1D}"
#endif

[Setup]
AppId={#SetupId}
AppName=Clipboard Saver
AppVersion={#AppVersion}
AppVerName=Clipboard Saver {#AppVersion}
VersionInfoVersion={#AppVersion}
DefaultDirName={localappdata}\Programs\ClipboardSaver
DefaultGroupName=Clipboard Saver
DisableProgramGroupPage=yes
DisableWelcomePage=no
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.17763
OutputDir={#OutputFolder}
OutputBaseFilename=ClipboardSaver-Setup-x64
SetupIconFile=..\resources\ClipboardSaver.ico
UninstallDisplayIcon={app}\ClipboardSaver.exe
CloseApplications=no
RestartApplications=no
#ifdef TestBuild
SetupMutex=ClipboardSaver.QA.Setup
#else
SetupMutex=ClipboardSaver.Setup
#endif
Compression=lzma2
SolidCompression=yes
UsePreviousLanguage=yes

[Languages]
Name: "en"; MessagesFile: "compiler:Default.isl"
Name: "ru"; MessagesFile: "compiler:Languages\Russian.isl"

[CustomMessages]
en.StartMenu=Create a Start menu shortcut
ru.StartMenu=Создать ярлык в меню «Пуск»
en.Startup=Start Clipboard Saver when I sign in to Windows
ru.Startup=Запускать Clipboard Saver при входе в Windows
en.StartApplication=Launch Clipboard Saver
ru.StartApplication=Запустить Clipboard Saver
en.SettingsPage=Portable settings
ru.SettingsPage=Настройки портативной версии
en.SettingsDescription=Transfer settings from a portable copy (optional)
ru.SettingsDescription=При желании перенесите настройки портативной версии
en.SettingsPrompt=Select ClipboardSaver.ini from your portable folder, or leave the field empty. Existing installed settings take precedence.
ru.SettingsPrompt=Выберите ClipboardSaver.ini из портативной папки или оставьте поле пустым. Существующие настройки установленной версии сохраняются.
en.SettingsFile=Portable settings file
ru.SettingsFile=Файл портативных настроек
en.InvalidSettings=Select an existing local ClipboardSaver.ini file.
ru.InvalidSettings=Выберите существующий локальный файл ClipboardSaver.ini.
en.TransferFailed=The settings file could not be copied.
ru.TransferFailed=Не удалось перенести файл настроек.
en.CloseFirst=Exit Clipboard Saver from its tray menu and try again. Wait until any active export is complete.
ru.CloseFirst=Дождитесь завершения сохранения и выйдите из Clipboard Saver через меню трея, затем повторите попытку.
en.Downgrade=This location contains a newer version of Clipboard Saver.
ru.Downgrade=В выбранном каталоге уже находится более новая версия Clipboard Saver.
en.InvalidUpdate=This package does not match the requested update or installation directory.
ru.InvalidUpdate=Пакет не соответствует запрошенному обновлению или каталогу установки.
en.RestartFailed=Clipboard Saver did not confirm its restart. Open it from the Start menu or installation folder.
ru.RestartFailed=Clipboard Saver не подтвердил перезапуск. Откройте его из меню «Пуск» или папки установки.
en.UninstallChoice=How should Clipboard Saver be removed?
ru.UninstallChoice=Как удалить Clipboard Saver?
en.UninstallChoiceInfo=Your exported PNG and TXT files and Windows clipboard history are kept in either mode.
ru.UninstallChoiceInfo=Сохранённые PNG и TXT и история буфера Windows сохраняются при любом режиме.
en.UninstallKeep=Uninstall and keep settings
ru.UninstallKeep=Удалить с сохранением настроек
en.UninstallPurge=Complete uninstall
ru.UninstallPurge=Полное удаление
en.UninstallPurgeConfirm=Permanently delete Clipboard Saver settings, favorites, the duplicate index and its diagnostic logs? These data cannot be restored by reinstalling. Your saved PNG and TXT files and Windows clipboard history will be kept.
ru.UninstallPurgeConfirm=Безвозвратно удалить настройки Clipboard Saver, избранное, индекс дубликатов и диагностические журналы? Переустановка не восстановит эти данные. Сохранённые PNG и TXT и история буфера Windows останутся.
en.UninstallPurgeSilent=Complete uninstall requires interactive confirmation.
ru.UninstallPurgeSilent=Для полного удаления требуется интерактивное подтверждение.
en.UninstallPurgeIncomplete=Some Clipboard Saver data could not be safely removed. See the uninstall log for details.
ru.UninstallPurgeIncomplete=Часть данных Clipboard Saver не удалось безопасно удалить. Подробности доступны в журнале деинсталляции.

[Tasks]
Name: "startmenu"; Description: "{cm:StartMenu}"
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; Flags: unchecked
Name: "startup"; Description: "{cm:Startup}"; Check: OfferStartup

[Files]
Source: "{#AppExe}"; DestDir: "{app}"; DestName: "ClipboardSaver.exe"; Flags: ignoreversion
Source: "{#AppExe}"; DestName: "ClipboardSaver-shutdown.exe"; Flags: dontcopy
Source: "..\resources\installed.flag"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\LICENSE"; DestDir: "{app}"; DestName: "LICENSE.txt"; Flags: ignoreversion
Source: "..\THIRD_PARTY_NOTICES.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\resources\icons\LICENSE"; DestDir: "{app}"; DestName: "Lucide-LICENSE.txt"; Flags: ignoreversion

[Icons]
#ifdef TestBuild
Name: "{app}\QaShortcuts\Start\Clipboard Saver"; Filename: "{app}\ClipboardSaver.exe"; Tasks: startmenu
Name: "{app}\QaShortcuts\Desktop\Clipboard Saver"; Filename: "{app}\ClipboardSaver.exe"; Tasks: desktopicon
#else
Name: "{userprograms}\Clipboard Saver"; Filename: "{app}\ClipboardSaver.exe"; Tasks: startmenu
Name: "{userdesktop}\Clipboard Saver"; Filename: "{app}\ClipboardSaver.exe"; Tasks: desktopicon
#endif

[Run]
#ifndef TestBuild
Filename: "{app}\ClipboardSaver.exe"; Description: "{cm:StartApplication}"; Flags: postinstall nowait skipifsilent; Check: NormalLaunch
#endif

[Code]
const
#ifdef TestBuild
  RunKey = 'Software\ClipboardSaver\InstallerQA\Run';
#else
  RunKey = 'Software\Microsoft\Windows\CurrentVersion\Run';
#endif
  RunValue = 'ClipboardSaver';
#if defined(RestartFixture) || defined(MaintenanceFixture)
  AppWindowClass = 'ClipboardSaver.UiFixture';
#else
  AppWindowClass = 'ClipboardSaver.MainWindow';
#endif
var
  PortablePage: TInputFileWizardPage;
  ExistingInstall, LegacyInstall, StartupChoiceLoaded: Boolean;
  RestartPending, RestartUnconfirmed: Boolean;
  PreviousVersion, ExpectedVersion: Int64;
  PreviousVersionText: String;

function RequestedUpdate: Boolean;
begin
  Result := ExpandConstant('{param:CSUPDATE|}') <> '';
end;

function NormalLaunch: Boolean;
begin
  Result := not RequestedUpdate;
end;

function ConfigFile: String;
begin
#ifdef TestBuild
  Result := ExpandConstant('{app}\QaConfig\ClipboardSaver.ini');
#else
  Result := ExpandConstant('{localappdata}\ClipboardSaver\ClipboardSaver.ini');
#endif
end;

function FirstInstall: Boolean;
begin
  Result := not ExistingInstall and not FileExists(ExpandConstant('{app}\ClipboardSaver.exe'));
end;

function OfferStartup: Boolean;
begin
  Result := FirstInstall and not WizardSilent;
end;

procedure InitializeWizard;
begin
  PortablePage := CreateInputFilePage(wpSelectTasks, CustomMessage('SettingsPage'),
    CustomMessage('SettingsDescription'), CustomMessage('SettingsPrompt'));
  PortablePage.Add(CustomMessage('SettingsFile'), 'ClipboardSaver.ini|ClipboardSaver.ini', '.ini');
#ifdef TestBuild
  PortablePage.Values[0] := ExpandConstant('{param:QAPortableSettings|}');
#endif
end;

procedure CurPageChanged(CurPageID: Integer);
var
  I: Integer;
  Saved: String;
begin
  if (CurPageID <> wpSelectTasks) or StartupChoiceLoaded or WizardSilent or (not FirstInstall) then Exit;
  StartupChoiceLoaded := True;
  Saved := GetIniString('ClipboardSaver','autorun','',ConfigFile);
  if (Saved <> '0') and (Saved <> '1') then Exit;
  for I := 0 to WizardForm.TasksList.Items.Count-1 do
    if WizardForm.TasksList.Items[I] = CustomMessage('Startup') then WizardForm.TasksList.Checked[I] := Saved = '1';
end;

function ShouldSkipPage(PageID: Integer): Boolean;
begin
  Result := ((PageID = PortablePage.ID) and FileExists(ConfigFile)) or
    (RequestedUpdate and ((PageID = wpSelectDir) or (PageID = wpSelectTasks) or (PageID = PortablePage.ID)));
end;

function GetDriveTypeW(Root: String): Cardinal; external 'GetDriveTypeW@kernel32.dll stdcall';
function GetPrivateProfileSectionW(Section, Buffer: String; Size: Cardinal; Filename: String): Cardinal;
  external 'GetPrivateProfileSectionW@kernel32.dll stdcall';

function LanguageOnlySeed(Config: String): Boolean;
var
  Buffer, Seed, LanguageValue: String;
  Count: Cardinal;
begin
  SetLength(Buffer, 256);
  Count := GetPrivateProfileSectionW('ClipboardSaver', Buffer, Length(Buffer), Config);
  LanguageValue := GetIniString('ClipboardSaver','uiLanguage','',Config);
  Seed := 'uiLanguage=' + LanguageValue;
  Result := (Count = 0) or (((LanguageValue = '0') or (LanguageValue = '1')) and (Count = Length(Seed) + 1) and
    (CompareText(Copy(Buffer, 1, Length(Seed)), Seed) = 0));
end;

function NextButtonClick(PageID: Integer): Boolean;
var
  SourceFile: String;
begin
  Result := True;
  if PageID = PortablePage.ID then begin
    SourceFile := Trim(PortablePage.Values[0]);
    if SourceFile <> '' then begin
      Result := (CompareText(ExtractFileName(SourceFile), 'ClipboardSaver.ini') = 0) and
        (Length(SourceFile) >= 3) and (Copy(SourceFile, 2, 2) = ':\') and
        (GetDriveTypeW(Copy(SourceFile, 1, 3)) in [2, 3]) and FileExists(SourceFile);
      if not Result then MsgBox(CustomMessage('InvalidSettings'), mbError, MB_OK);
    end;
  end;
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  AppExePath, BundledExe, RequestedDirectory, BundledVersion: String;
  VersionRead, InstalledVersionRead: Boolean;
  Code: Integer;
begin
  Result := '';
  AppExePath := ExpandConstant('{app}\ClipboardSaver.exe');
  BundledExe := ExpandConstant('{tmp}\ClipboardSaver-shutdown.exe');
  ExistingInstall := FileExists(AppExePath);
  if not FileExists(BundledExe) then
    ExtractTemporaryFile('ClipboardSaver-shutdown.exe');
  InstalledVersionRead := GetPackedVersion(AppExePath, PreviousVersion);
  VersionRead := GetPackedVersion(BundledExe, ExpectedVersion);
  if InstalledVersionRead then begin
    LegacyInstall := ComparePackedVersion(PreviousVersion, PackVersionComponents(1,3,0,0)) < 0;
    if VersionRead and (ComparePackedVersion(PreviousVersion, ExpectedVersion) > 0) then begin
      Result := CustomMessage('Downgrade');
      Exit;
    end;
  end;
  if RequestedUpdate then begin
    RequestedDirectory := RemoveBackslashUnlessRoot(ExpandFileName(ExpandConstant('{param:CSUPDATE|}')));
    if (not InstalledVersionRead) or (not VersionRead) or
       (not FileExists(ExpandConstant('{app}\installed.flag'))) or
       (CompareText(RemoveBackslashUnlessRoot(ExpandConstant('{app}')), RequestedDirectory) <> 0) or
       (ExpandConstant('{param:CSTARGET|}') <> '{#AppVersion}') or
       (not GetVersionNumbersString(BundledExe, BundledVersion)) or (BundledVersion <> '{#AppVersion}.0') or
       (ComparePackedVersion(PreviousVersion, ExpectedVersion) >= 0) or
       (not GetVersionNumbersString(AppExePath, PreviousVersionText)) then begin
      Result := CustomMessage('InvalidUpdate');
      Exit;
    end;
  end;
#if !defined(TestBuild) || defined(RestartFixture) || defined(MaintenanceFixture)
  if ExistingInstall and (FindWindowByClassName(AppWindowClass) <> 0) then begin
    if (not ExecAsOriginalUser(BundledExe, '--shutdown "' + AppExePath + '"', '',
      SW_HIDE, ewWaitUntilTerminated, Code)) or (Code <> 0) or
      (FindWindowByClassName(AppWindowClass) <> 0) then begin
      Result := CustomMessage('CloseFirst');
      Exit;
    end;
  end;
  RestartPending := RequestedUpdate;
#ifdef RestartFixture
  if ExpandConstant('{param:QAABORT|0}') = '1' then Result := CustomMessage('InvalidUpdate');
#endif
#endif
end;

function StartupCommand: String;
begin
  Result := '"' + ExpandConstant('{app}\ClipboardSaver.exe') + '" --startup';
end;

function SendMessageTimeoutW(Window: HWND; Msg: Cardinal; WParam, LParam: LongInt;
  Flags, Timeout: Cardinal; var Reply: LongWord): LongInt; external 'SendMessageTimeoutW@user32.dll stdcall';

function ConfirmUpdatedProcess: Boolean;
var
  I: Integer;
  Window: HWND;
  Reply: LongWord;
begin
  Result := False;
  for I := 1 to 60 do begin
    Window := FindWindowByClassName(AppWindowClass);
    { WM_APP + 34 is updateRestartReady in the application. }
    if (Window <> 0) and (SendMessageTimeoutW(Window, $8000 + 34, 0, 0, 3, 100, Reply) <> 0) and (Reply = 1) then begin
      Result := True;
      Exit;
    end;
    Sleep(100);
  end;
end;

procedure LaunchUpdatedApp;
var
  AppExePath: String;
  ActualVersion: Int64;
  Code: Integer;
begin
  RestartPending := False;
  AppExePath := ExpandConstant('{app}\ClipboardSaver.exe');
  if GetPackedVersion(AppExePath,ActualVersion) and (ActualVersion = ExpectedVersion) and
     ExecAsOriginalUser(AppExePath, '--updated {#AppVersion}', ExpandConstant('{app}'), SW_SHOWNORMAL, ewNoWait, Code) and
     ConfirmUpdatedProcess then begin
    Log('Clipboard Saver confirmed the updated version after restart.');
  end else begin
    RestartUnconfirmed := True;
    Log('Clipboard Saver did not confirm the updated version.');
    SuppressibleMsgBox(CustomMessage('RestartFailed'), mbError, MB_OK, IDOK);
  end;
end;

function GetCustomSetupExitCode: Integer;
begin
  if RestartUnconfirmed then Result := 20
  else Result := 0;
end;

procedure CurStepChanged(CurStep: TSetupStep);
var
  Config, OldCommand: String;
  StartSelected: Boolean;
begin
  if (CurStep = ssDone) and RestartPending then LaunchUpdatedApp;
  if CurStep <> ssPostInstall then Exit;
  Config := ConfigFile;
  if not FileExists(Config) then begin
    if not ForceDirectories(ExtractFileDir(Config)) then
      RaiseException(CustomMessage('TransferFailed'));
    if Trim(PortablePage.Values[0]) <> '' then begin
      if not CopyFile(Trim(PortablePage.Values[0]), Config, True) then
        RaiseException(CustomMessage('TransferFailed'));
    end else begin
      if not SetIniString('ClipboardSaver', 'uiLanguage', IntToStr(Ord(ActiveLanguage = 'en')), Config) then
        RaiseException(CustomMessage('TransferFailed'));
    end;
  end;
  if LegacyInstall and LanguageOnlySeed(Config) then
    if not SetIniString('ClipboardSaver','setupComplete','1',Config) then
      RaiseException(CustomMessage('TransferFailed'));
  if WizardSilent then StartSelected := ExpandConstant('{param:AUTOSTART|0}') = '1'
  else StartSelected := WizardIsTaskSelected('startup');
  if not ExistingInstall and StartSelected then begin
    if not RegQueryStringValue(HKCU, RunKey, RunValue, OldCommand) then begin
      RegWriteStringValue(HKCU, RunKey, RunValue, StartupCommand);
    end else if CompareText(OldCommand, StartupCommand) <> 0 then begin
      Log('Existing ClipboardSaver sign-in command preserved.');
    end;
  end;
end;

procedure DeinitializeSetup;
var
  AppExePath, VersionText: String;
  ActualVersion: Int64;
  Code: Integer;
begin
  if not RestartPending then Exit;
  AppExePath := ExpandConstant('{app}\ClipboardSaver.exe');
  if GetPackedVersion(AppExePath,ActualVersion) and (ActualVersion = PreviousVersion) then begin
    VersionText := Copy(PreviousVersionText,1,Length(PreviousVersionText)-2);
    if ExecAsOriginalUser(AppExePath, '--update-recovered ' + VersionText, ExpandConstant('{app}'),
       SW_SHOWNORMAL, ewNoWait, Code) then begin
      Log('The previous Clipboard Saver version was reopened after the update ended.');
      Exit;
    end;
  end;
  Log('Clipboard Saver could not restart the previous version.');
  SuppressibleMsgBox(CustomMessage('RestartFailed'), mbError, MB_OK, IDOK);
end;

#include "maintenance.iss"
