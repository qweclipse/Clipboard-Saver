#ifndef AppVersion
  #error Supply AppVersion from VERSION using scripts/package-release.ps1.
#endif
#ifndef AppExe
  #error Supply AppExe from the x64 Release build.
#endif
#ifndef OutputFolder
  #define OutputFolder "..\dist"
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
Filename: "{app}\ClipboardSaver.exe"; Description: "{cm:StartApplication}"; Flags: postinstall nowait skipifsilent
#endif

[Code]
const
#ifdef TestBuild
  RunKey = 'Software\ClipboardSaver\InstallerQA\Run';
#else
  RunKey = 'Software\Microsoft\Windows\CurrentVersion\Run';
#endif
  RunValue = 'ClipboardSaver';
var
  PortablePage: TInputFileWizardPage;
  ExistingInstall, LegacyInstall: Boolean;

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

function ShouldSkipPage(PageID: Integer): Boolean;
begin
  Result := (PageID = PortablePage.ID) and FileExists(ConfigFile);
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
  Existing: Int64;
  ThisVersion: Int64;
#ifndef TestBuild
  Code: Integer;
#endif
begin
  Result := '';
  ExistingInstall := FileExists(ExpandConstant('{app}\ClipboardSaver.exe'));
  if not FileExists(ExpandConstant('{tmp}\ClipboardSaver-shutdown.exe')) then
    ExtractTemporaryFile('ClipboardSaver-shutdown.exe');
  if GetPackedVersion(ExpandConstant('{app}\ClipboardSaver.exe'), Existing) then begin
    LegacyInstall := ComparePackedVersion(Existing, PackVersionComponents(1,3,0,0)) < 0;
    if GetPackedVersion(ExpandConstant('{tmp}\ClipboardSaver-shutdown.exe'), ThisVersion) and
       (ComparePackedVersion(Existing, ThisVersion) > 0) then begin
      Result := CustomMessage('Downgrade');
      Exit;
    end;
  end;
#ifndef TestBuild
  if FindWindowByClassName('ClipboardSaver.MainWindow') <> 0 then begin
    if not Exec(ExpandConstant('{tmp}\ClipboardSaver-shutdown.exe'), '--shutdown', '',
      SW_HIDE, ewWaitUntilTerminated, Code) or (Code <> 0) then
      Result := CustomMessage('CloseFirst');
    if FindWindowByClassName('ClipboardSaver.MainWindow') <> 0 then
      Result := CustomMessage('CloseFirst');
  end;
#endif
end;

function StartupCommand: String;
begin
  Result := '"' + ExpandConstant('{app}\ClipboardSaver.exe') + '" --startup';
end;

procedure CurStepChanged(CurStep: TSetupStep);
var
  Config, OldCommand: String;
  StartSelected: Boolean;
begin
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

function InitializeUninstall: Boolean;
#ifndef TestBuild
var
  Code: Integer;
#endif
begin
  Result := True;
#ifndef TestBuild
  if FindWindowByClassName('ClipboardSaver.MainWindow') = 0 then Exit;
  Result := Exec(ExpandConstant('{app}\ClipboardSaver.exe'), '--shutdown', '',
    SW_HIDE, ewWaitUntilTerminated, Code) and (Code = 0) and
    (FindWindowByClassName('ClipboardSaver.MainWindow') = 0);
  if not Result then SuppressibleMsgBox(CustomMessage('CloseFirst'), mbError, MB_OK, IDOK);
#endif
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  Existing: String;
begin
  if (CurUninstallStep = usUninstall) and
    RegQueryStringValue(HKCU, RunKey, RunValue, Existing) and
    (CompareText(Existing, StartupCommand) = 0) then
    RegDeleteValue(HKCU, RunKey, RunValue);
end;
