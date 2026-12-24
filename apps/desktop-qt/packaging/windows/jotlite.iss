; JotLite Native Qt 6 Windows Installer (Inno Setup 6)
#ifndef AppVersion
  #define AppVersion "0.3.2"
#endif
#ifndef StageDir
  #define StageDir "..\..\dist\JotLite-Native-Windows-x64"
#endif
#ifndef IconPath
  #define IconPath "..\..\resources\icons\icon.ico"
#endif
#ifndef OutputDir
  #define OutputDir "."
#endif
#ifndef OutputBaseFilename
  #define OutputBaseFilename "JotLite-v0.3.2-windows-x64-setup"
#endif

[Setup]
AppId={{B6E2A3F4-89C1-4D7E-A912-3F8C6D4E210A}
AppName=JotLite
AppVersion={#AppVersion}
AppVerName=JotLite {#AppVersion}
AppPublisher=JotLite
AppPublisherURL=https://github.com/feimao999/jotlite
AppSupportURL=https://github.com/feimao999/jotlite/issues
DefaultDirName={autopf}\JotLite
DefaultGroupName=JotLite
AllowNoIcons=yes
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
DisableProgramGroupPage=yes
SetupIconFile={#IconPath}
UninstallDisplayIcon={app}\jotlite.exe
UninstallDisplayName=JotLite
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
CloseApplications=yes
RestartApplications=no
OutputDir={#OutputDir}
OutputBaseFilename={#OutputBaseFilename}

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"

[Files]
Source: "{#StageDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{autoprograms}\JotLite"; Filename: "{app}\jotlite.exe"
Name: "{autodesktop}\JotLite"; Filename: "{app}\jotlite.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\jotlite.exe"; Description: "{cm:LaunchProgram,JotLite}"; Flags: nowait postinstall skipifsilent
