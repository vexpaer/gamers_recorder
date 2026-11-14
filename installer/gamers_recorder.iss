; Inno Setup Script for gamers_recorder v0.1.2 (Windows x64 Native Instant Replay)
; Supports non-admin per-user installation, system tray startup, and clean uninstallation.

#define MyAppName "gamers_recorder"
#define MyAppVersion "0.1.2"
#define MyAppPublisher "gamers_recorder Open Source Project"
#define MyAppURL "https://github.com/vexpaer/gamers_recorder"
#define MyAppExeName "gamers_recorder.exe"

[Setup]
AppId={{8F9B3A2C-6E41-4A1D-9C72-5E10B8D4F010}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppPublisher={#MyAppPublisher}
AppPublisherURL={#MyAppURL}
AppSupportURL={#MyAppURL}
AppUpdatesURL={#MyAppURL}
DefaultDirName={autopf}\{#MyAppName}
DefaultGroupName={#MyAppName}
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputDir=..\dist
OutputBaseFilename=gamers_recorder-setup-{#MyAppVersion}-x64
SetupIconFile=..\resources\gamers_recorder.ico
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
UninstallDisplayIcon={app}\{#MyAppExeName}

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"
Name: "startup"; Description: "Start {#MyAppName} automatically when Windows starts (System Tray)"; GroupDescription: "Background Recording:"

[Files]
Source: "..\build\Release\gamers_recorder.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\build\Release\gamers_recorder_installer.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\include\gamers_recorder\sdk\gamers_recorder_sdk.h"; DestDir: "{app}\sdk"; Flags: ignoreversion
Source: "..\README.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\LICENSE"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{group}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"
Name: "{group}\Uninstall {#MyAppName}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; Tasks: desktopicon

[Registry]
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "{#MyAppName}"; ValueData: """{app}\{#MyAppExeName}"" --minimized"; Flags: uninsdeletevalue; Tasks: startup

[Run]
Filename: "{app}\{#MyAppExeName}"; Description: "Launch {#MyAppName} Studio & Instant Replay"; Flags: nowait postinstall skipifsilent
