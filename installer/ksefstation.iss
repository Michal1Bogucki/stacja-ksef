; Stacja KSeF (KSeF Station) — Windows 11 Installer (Inno Setup 6)
; Primary language: Polish (Polski), secondary: English.

#define MyAppName "Stacja KSeF (BETA)"
#define MyAppVersion "0.1.0-beta.3"
#define MyAppPublisher "Stacja KSeF"
#define MyAppExeName "ksefstation.exe"
#define MySourceDir "..\dist\KSeFStation-Windows11-x64"

[Setup]
AppId={{8E9A7B2C-4F1D-4D8E-9A54-3B61F208C190}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppVerName={#MyAppName} {#MyAppVersion}
AppPublisher={#MyAppPublisher}
DefaultDirName={autopf}\Stacja KSeF
DefaultGroupName={#MyAppName}
AllowNoIcons=yes
LicenseFile=..\LICENSE
OutputDir=..\dist
OutputBaseFilename=StacjaKSeF-Setup-{#MyAppVersion}-x64
SetupIconFile=..\share\ksefstation.ico
UninstallDisplayIcon={app}\{#MyAppExeName}
Compression=lzma2/ultra64
SolidCompression=yes
WizardStyle=modern
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
ShowLanguageDialog=auto

[Languages]
; Polish is listed first so it is the primary default language of the installer.
Name: "polish"; MessagesFile: "compiler:Languages\Polish.isl"
Name: "english"; MessagesFile: "compiler:Default.isl"

[CustomMessages]
polish.LaunchApp=Uruchom program Stacja KSeF po zakończeniu instalacji
english.LaunchApp=Launch KSeF Station after installation
polish.DesktopIcon=Utwórz skrót na pulpicie
english.DesktopIcon=Create a desktop shortcut

[Tasks]
Name: "desktopicon"; Description: "{cm:DesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
Source: "{#MySourceDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{group}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; IconFilename: "{app}\{#MyAppExeName}"
Name: "{group}\{cm:UninstallProgram,{#MyAppName}}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; Tasks: desktopicon

[Run]
Filename: "{app}\{#MyAppExeName}"; Description: "{cm:LaunchApp}"; Flags: nowait postinstall skipifsilent
