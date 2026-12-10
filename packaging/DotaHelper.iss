; Inno Setup 6 Multi-Language Installer (EN / RU / zh-CN / zh-TW) for DotaHelper v2.3 (Pure C++20 Native Edition)
#define MyAppName "DotaHelper"
#define MyAppVersion "2.3.1"
#define MyAppPublisher "beanbo"
#define MyAppURL "https://github.com/beanbo/DotaHelper"
#define MyAppExeName "DotaHelper.exe"

[Setup]
AppId={{E8A9C2F1-4B3D-4A7E-9F11-7D4C51B20821}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppVerName={#MyAppName} {#MyAppVersion}
AppPublisher={#MyAppPublisher}
AppPublisherURL={#MyAppURL}
AppSupportURL={#MyAppURL}/issues
AppUpdatesURL={#MyAppURL}/releases
; Install strictly per-user (asInvoker) so in-app GitHub auto-updates never trigger UAC or mode dialogs!
DefaultDirName={localappdata}\Programs\{#MyAppName}
DefaultGroupName={#MyAppName}
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
OutputDir=..\dist\installer
OutputBaseFilename=DotaHelperSetup
SetupIconFile=..\assets\dota_helper.ico
UninstallDisplayIcon={app}\{#MyAppExeName}
UninstallDisplayName={#MyAppName}
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
ShowLanguageDialog=auto
ArchitecturesInstallIn64BitMode=x64compatible
CloseApplications=force
RestartApplications=no

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"
Name: "russian"; MessagesFile: "compiler:Languages\Russian.isl"
Name: "chinesesimplified"; MessagesFile: "compiler:Default.isl,languages\ChineseSimplified.isl"
Name: "chinesetraditional"; MessagesFile: "compiler:Default.isl,languages\ChineseTraditional.isl"

[CustomMessages]
english.DesktopIcon=Create a desktop shortcut
english.AdditionalIcons=Additional shortcuts:
english.AutoStart=Launch DotaHelper automatically with Windows (minimized to tray)
english.AutoStartGroup=Startup:
english.UninstallApp=Uninstall DotaHelper
english.LaunchApp=Launch DotaHelper

russian.DesktopIcon=Создать значок на рабочем столе
russian.AdditionalIcons=Дополнительные значки:
russian.AutoStart=Запускать DotaHelper автоматически вместе с Windows (свёрнутым в трей)
russian.AutoStartGroup=Автозагрузка:
russian.UninstallApp=Удалить DotaHelper
russian.LaunchApp=Запустить DotaHelper

chinesesimplified.DesktopIcon=创建桌面快捷方式
chinesesimplified.AdditionalIcons=附加快捷方式：
chinesesimplified.AutoStart=随 Windows 自动启动 DotaHelper（最小化到系统托盘）
chinesesimplified.AutoStartGroup=开机启动：
chinesesimplified.UninstallApp=卸载 DotaHelper
chinesesimplified.LaunchApp=启动 DotaHelper

chinesetraditional.DesktopIcon=建立桌面捷徑
chinesetraditional.AdditionalIcons=其他捷徑：
chinesetraditional.AutoStart=隨 Windows 自動啟動 DotaHelper（最小化至系統匣）
chinesetraditional.AutoStartGroup=開機啟動：
chinesetraditional.UninstallApp=解除安裝 DotaHelper
chinesetraditional.LaunchApp=啟動 DotaHelper

[Tasks]
Name: "desktopicon"; Description: "{cm:DesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: checkedonce
Name: "autostart"; Description: "{cm:AutoStart}"; GroupDescription: "{cm:AutoStartGroup}"; Flags: unchecked

[InstallDelete]
; Clean up leftover Python v1 _internal directory when upgrading from v1.0.0 -> v2.x!
Type: filesandordirs; Name: "{app}\_internal"

[Files]
; Standalone native C++20 binary (1.6 MB, static CRT, zero external DLLs!)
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
; Official Dark Carnival 4-Language DB, Meta Rules, Gold & Splashy OCR Atlases & Pre-extracted PNG Icons
Source: "..\data\dark_carnival_db.json"; DestDir: "{app}\data"; Flags: ignoreversion
Source: "..\data\meta_rules.json"; DestDir: "{app}\data"; Flags: ignoreversion
Source: "..\data\gold_digits.bin"; DestDir: "{app}\data"; Flags: ignoreversion
Source: "..\data\splashy_stats.bin"; DestDir: "{app}\data"; Flags: ignoreversion
Source: "..\data\icons\*"; DestDir: "{app}\data\icons"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{group}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; IconFilename: "{app}\{#MyAppExeName}"
Name: "{group}\{cm:UninstallApp}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; IconFilename: "{app}\{#MyAppExeName}"; Tasks: desktopicon

[Registry]
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "{#MyAppName}"; ValueData: """{app}\{#MyAppExeName}"" --minimized"; Flags: uninsdeletevalue; Tasks: autostart

[Run]
Filename: "{app}\{#MyAppExeName}"; Parameters: "--show"; Description: "{cm:LaunchApp}"; Flags: nowait postinstall skipifsilent
; Auto-relaunch DotaHelper visibly immediately after silent in-app GitHub auto-update finishes!
Filename: "{app}\{#MyAppExeName}"; Parameters: "--show"; Flags: nowait skipifnotsilent
