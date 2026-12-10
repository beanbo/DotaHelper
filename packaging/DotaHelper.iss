; Inno Setup 6 Russian Installer for DotaHelper v2.0 (Pure C++20 Native Edition)
#define MyAppName "DotaHelper"
#define MyAppTitle "DotaHelper — Балаган безумия"
#define MyAppVersion "2.2.4"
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
; Install strictly per-user (asInvoker) so in-app GitHub auto-updates never trigger UAC or mode dialogs!
DefaultDirName={localappdata}\Programs\{#MyAppName}
DefaultGroupName={#MyAppTitle}
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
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
RestartApplications=no

[Languages]
Name: "russian"; MessagesFile: "compiler:Languages\Russian.isl"

[Tasks]
Name: "desktopicon"; Description: "Создать значок на рабочем столе"; GroupDescription: "Дополнительные значки:"; Flags: checkedonce
Name: "autostart"; Description: "Запускать DotaHelper автоматически вместе с Windows (свёрнутым в трей)"; GroupDescription: "Автозагрузка:"; Flags: unchecked

[InstallDelete]
; Clean up leftover Python v1 _internal directory when upgrading from v1.0.0 -> v2.0.0!
Type: filesandordirs; Name: "{app}\_internal"

[Files]
; Standalone native C++20 binary (1.5 MB, static CRT, zero external DLLs!)
Source: "..\native\build\Release\DotaHelper.exe"; DestDir: "{app}"; Flags: ignoreversion
; Phone Live HUD PWA assets
Source: "..\web\index.html"; DestDir: "{app}\web"; Flags: ignoreversion
Source: "..\web\app.js"; DestDir: "{app}\web"; Flags: ignoreversion
Source: "..\web\styles.css"; DestDir: "{app}\web"; Flags: ignoreversion
Source: "..\web\manifest.webmanifest"; DestDir: "{app}\web"; Flags: ignoreversion
Source: "..\web\sw.js"; DestDir: "{app}\web"; Flags: ignoreversion
Source: "..\web\icon-192.png"; DestDir: "{app}\web"; Flags: ignoreversion
Source: "..\web\icon-512.png"; DestDir: "{app}\web"; Flags: ignoreversion
; App icon assets
Source: "..\assets\dota_helper.png"; DestDir: "{app}\assets"; Flags: ignoreversion
; Official Dark Carnival DB, Meta Rules, Gold OCR Atlas & Pre-extracted PNG Icons
Source: "..\data\dark_carnival_db.json"; DestDir: "{app}\data"; Flags: ignoreversion
Source: "..\data\meta_rules.json"; DestDir: "{app}\data"; Flags: ignoreversion
Source: "..\data\gold_digits.bin"; DestDir: "{app}\data"; Flags: ignoreversion
Source: "..\data\splashy_stats.bin"; DestDir: "{app}\data"; Flags: ignoreversion
Source: "..\data\icons\*"; DestDir: "{app}\data\icons"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{group}\{#MyAppTitle}"; Filename: "{app}\{#MyAppExeName}"; IconFilename: "{app}\{#MyAppExeName}"
Name: "{group}\Удалить {#MyAppName}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; IconFilename: "{app}\{#MyAppExeName}"; Tasks: desktopicon

[Registry]
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "{#MyAppName}"; ValueData: """{app}\{#MyAppExeName}"" --minimized"; Flags: uninsdeletevalue; Tasks: autostart

[Run]
Filename: "{app}\{#MyAppExeName}"; Parameters: "--show"; Description: "Запустить {#MyAppTitle}"; Flags: nowait postinstall skipifsilent
; Auto-relaunch DotaHelper visibly immediately after silent in-app GitHub auto-update finishes!
Filename: "{app}\{#MyAppExeName}"; Parameters: "--show"; Flags: nowait skipifnotsilent
