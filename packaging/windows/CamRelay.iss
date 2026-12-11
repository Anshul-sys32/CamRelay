[Setup]
AppId=CamRelay.Native
AppName=CamRelay
AppVersion=0.1.1
AppPublisher=CamRelay
AppPublisherURL=https://github.com/Anshul-sys32/CamRelay
DefaultDirName={autopf}\CamRelay
DisableDirPage=yes
UsePreviousAppDir=no
DefaultGroupName=CamRelay
PrivilegesRequired=admin
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputDir=..\..\packages
OutputBaseFilename=CamRelay-Windows-x64-Setup
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
SetupIconFile=..\..\dist\camrelay.ico
UninstallDisplayIcon={app}\camrelay.exe
CloseApplications=yes
RestartApplications=no

[Files]
Source: "..\..\dist\*"; Excludes: "camrelay_camera.dll"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "..\..\dist\camrelay_camera.dll"; DestDir: "{app}"; Flags: ignoreversion regserver 64bit

[Tasks]
Name: "desktopicon"; Description: "Create a desktop shortcut"; Flags: unchecked

[Icons]
Name: "{group}\CamRelay"; Filename: "{app}\camrelay.exe"; WorkingDir: "{app}"
Name: "{group}\Uninstall CamRelay"; Filename: "{uninstallexe}"
Name: "{autodesktop}\CamRelay"; Filename: "{app}\camrelay.exe"; WorkingDir: "{app}"; Tasks: desktopicon

[Run]
Filename: "{app}\camrelay.exe"; Description: "Launch CamRelay"; Flags: nowait postinstall skipifsilent runasoriginaluser
