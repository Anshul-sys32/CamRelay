[Setup]
AppId=CamRelay.Native
AppName=CamRelay
AppVersion=0.1.0
AppPublisher=CamRelay
AppPublisherURL=https://github.com/Anshul-sys32/CamRelay
DefaultDirName={localappdata}\Programs\CamRelay
DefaultGroupName=CamRelay
PrivilegesRequired=lowest
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputDir=..\..\packages
OutputBaseFilename=CamRelay-Windows-x64-Setup
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
UninstallDisplayIcon={app}\camrelay.exe
CloseApplications=yes
RestartApplications=no

[Files]
Source: "..\..\dist\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{group}\CamRelay"; Filename: "{app}\camrelay.exe"; WorkingDir: "{app}"
Name: "{group}\Uninstall CamRelay"; Filename: "{uninstallexe}"

[Tasks]
Name: "desktopicon"; Description: "Create a desktop shortcut"; Flags: unchecked

[Icons]
Name: "{autodesktop}\CamRelay"; Filename: "{app}\camrelay.exe"; WorkingDir: "{app}"; Tasks: desktopicon

[Run]
Filename: "{app}\camrelay.exe"; Description: "Launch CamRelay"; Flags: nowait postinstall skipifsilent
