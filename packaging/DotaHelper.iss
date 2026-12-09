; Inno Setup 6 Russian Installer for DotaHelper — Балаган безумия
#define MyAppName "DotaHelper"
#define MyAppTitle "DotaHelper — Балаган безумия"
#define MyAppVersion "1.0.0"
#define MyAppPublisher "beanbo"
#define MyAppURL "https://github.com/beanbo/DotaHelper"
#define MyAppExeName "DotaHelper.exe"

[Setup]
AppId={{E8A9C2F1-4B3D-4A7E-9F11-7D4C51B20821}
AppName={#MyAppTitle}
AppVersion={#MyAppVersion}
AppVerName={#MyAppTitle} {#MyAppVersion}
AppPublisher={#MyAppPublisher}
AppPublisherURL={#MyAppURL}
AppSupportURL={#MyAppURL}/issues
AppUpdatesURL={#MyAppURL}/releases
; Install per-user so silent GitHub auto-updates never fail or spam UAC!
DefaultDirName={localappdata}\Programs\{#MyAppName}
DefaultGroupName={#MyAppTitle}
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
OutputDir=..\dist\installer
OutputBaseFilename=DotaHelperSetup
SetupIconFile=..\assets\dota_helper.ico
UninstallDisplayIcon={app}\{#MyAppExeName}
UninstallDisplayName={#MyAppTitle}
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
ArchitecturesInstallIn64BitMode=x64compatible
CloseApplications=force
RestartApplications=yes

[Languages]
Name: "russian"; MessagesFile: "compiler:Languages\Russian.isl"

[Tasks]
Name: "desktopicon"; Description: "Создать значок на рабочем столе"; GroupDescription: "Дополнительные значки:"; Flags: checkedonce
Name: "autostart"; Description: "Запускать DotaHelper автоматически вместе с Windows (свёрнутым в трей)"; GroupDescription: "Автозагрузка:"; Flags: unchecked

[Files]
Source: "..\dist\DotaHelper\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{group}\{#MyAppTitle}"; Filename: "{app}\{#MyAppExeName}"; IconFilename: "{app}\{#MyAppExeName}"
Name: "{group}\Удалить {#MyAppName}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; IconFilename: "{app}\{#MyAppExeName}"; Tasks: desktopicon

[Registry]
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "{#MyAppName}"; ValueData: """{app}\{#MyAppExeName}"" --minimized"; Flags: uninsdeletevalue; Tasks: autostart

[Run]
Filename: "{app}\{#MyAppExeName}"; Description: "Запустить {#MyAppTitle}"; Flags: nowait postinstall skipifsilent
