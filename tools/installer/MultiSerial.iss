#ifndef Payload
  #error Run New-Installer.ps1 to validate the application files first.
#endif
#define AppExe "MultiSerialQt.exe"
#define AppVer GetFileVersion(Payload + "\" + AppExe)
#define Repo "https://github.com/usejuyotemu82-boop/MultiSerial"

[Setup]
AppId={{57FE7C26-76C7-47E1-8393-466F65905BBE}
AppName=MultiSerial
AppVersion={#AppVer}
AppVerName=MultiSerial {#AppVer}
AppPublisher=MultiCOMLab
AppPublisherURL={#Repo}
AppSupportURL={#Repo}/issues
AppUpdatesURL={#Repo}/releases
AppCopyright=Copyright (C) MultiCOMLab
VersionInfoVersion={#AppVer}
VersionInfoProductVersion={#AppVer}
VersionInfoCompany=MultiCOMLab
VersionInfoProductName=MultiSerial
VersionInfoDescription=MultiSerial Setup
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequired=lowest
DefaultDirName={localappdata}\Programs\MultiSerial
DisableDirPage=no
DisableProgramGroupPage=yes
UninstallDisplayIcon={app}\{#AppExe}
SetupIconFile=..\..\src\ui\assets\app.ico
WizardStyle=modern
ShowLanguageDialog=auto
Compression=lzma2
SolidCompression=yes
CloseApplications=no
RestartApplications=no
OutputBaseFilename=MultiSerial-v{#AppVer}-win64-Setup

[Languages]
Name: "zh"; MessagesFile: "compiler:Languages\ChineseSimplified.isl"
Name: "en"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
Source: "{#Payload}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{userprograms}\MultiSerial"; Filename: "{app}\{#AppExe}"; WorkingDir: "{app}"; Parameters: "--language {language}"
Name: "{userdesktop}\MultiSerial"; Filename: "{app}\{#AppExe}"; WorkingDir: "{app}"; Parameters: "--language {language}"; Tasks: desktopicon

[Run]
Filename: "{app}\{#AppExe}"; Parameters: "--language {language}"; Description: "{cm:LaunchProgram,MultiSerial}"; Flags: nowait postinstall skipifsilent

[Code]
function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  Result := '';
  if FileExists(AddBackslash(WizardDirValue) + '.deployed-files.txt') then
  begin
    if ActiveLanguage = 'zh' then
      Result := '这是开发构建目录，请选择其他安装目录。'
    else
      Result := 'This is a development build directory. Choose a different folder.';
  end;
end;
