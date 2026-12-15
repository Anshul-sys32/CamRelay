[Setup]
AppId=CamRelay.Native
AppName=CamRelay
AppVersion=0.1.10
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
Source: "..\..\dist\*"; Excludes: "camrelay_camera.dll,camrelay_mf_camera.dll,camrelay_mf_1080p60.dll"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "..\..\dist\camrelay_camera.dll"; DestDir: "{app}"; Flags: ignoreversion regserver 64bit; Check: UseDirectShow
Source: "..\..\dist\camrelay_camera.dll"; DestDir: "{app}"; Flags: ignoreversion; Check: not UseDirectShow
Source: "..\..\dist\camrelay_mf_camera.dll"; DestDir: "{app}"; Flags: ignoreversion regserver 64bit; Check: IsWindows11

[InstallDelete]
Type: files; Name: "{app}\camrelay_mf_1080p60.dll"

[Tasks]
Name: "legacycamera"; Description: "Use DirectShow compatibility camera instead of Windows 11 native camera"; Flags: unchecked; Check: IsWindows11
Name: "desktopicon"; Description: "Create a desktop shortcut"; Flags: unchecked

[Icons]
Name: "{group}\CamRelay"; Filename: "{app}\camrelay.exe"; WorkingDir: "{app}"
Name: "{group}\Uninstall CamRelay"; Filename: "{uninstallexe}"
Name: "{autodesktop}\CamRelay"; Filename: "{app}\camrelay.exe"; WorkingDir: "{app}"; Tasks: desktopicon

[Run]
Filename: "{app}\camrelay.exe"; Description: "Launch CamRelay"; Flags: nowait postinstall skipifsilent runasoriginaluser


[Code]
function IsWindows11: Boolean;
var
  V: TWindowsVersion;
begin
  GetWindowsVersionEx(V);
  Result := (V.Major >= 10) and (V.Build >= 22000);
end;

function UseDirectShow: Boolean;
begin
  Result := (not IsWindows11) or WizardIsTaskSelected('legacycamera');
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  RegisteredPath, ExpectedPath: String;
  Code: Integer;
begin
  Result := '';
  { Retire only the old CamRelay high-rate COM class at this installation path. }
  ExpectedPath := ExpandConstant('{app}\camrelay_mf_1080p60.dll');
  if RegQueryStringValue(HKLM64, 'Software\Classes\CLSID\{D06172CE-4D47-45AD-8E50-7C59C0DA55AC}\InprocServer32', '', RegisteredPath) then begin
    if CompareText(RegisteredPath, ExpectedPath) <> 0 then begin
      Result := 'An older CamRelay camera is registered at another path. Uninstall that copy first.';
      exit;
    end;
    if FileExists(ExpectedPath) then begin
      if (not Exec(ExpandConstant('{sys}\regsvr32.exe'), '/s /u "' + ExpectedPath + '"', '', SW_HIDE, ewWaitUntilTerminated, Code)) or (Code <> 0) then begin
        Result := 'Could not unregister the old 1080p60 camera. Close CamRelay and camera clients, then retry.';
        exit;
      end;
    end else begin
      if not RegDeleteKeyIncludingSubkeys(HKLM64, 'Software\Classes\CLSID\{D06172CE-4D47-45AD-8E50-7C59C0DA55AC}') then begin
        Result := 'Could not remove the obsolete CamRelay camera registration.';
        exit;
      end;
    end;
  end;
  if not UseDirectShow then begin
    ExpectedPath := ExpandConstant('{app}\camrelay_camera.dll');
    if RegQueryStringValue(HKLM64, 'Software\Classes\CLSID\{E6F5F927-8EA4-4B9D-B72C-2BE40D7D02C1}\InprocServer32', '', RegisteredPath) then begin
      if (CompareText(RegisteredPath, ExpectedPath) <> 0) or (not FileExists(ExpectedPath)) then begin
        Result := 'Another CamRelay DirectShow installation is registered. Uninstall the older CamRelay first.';
        exit;
      end;
      if (not Exec(ExpandConstant('{sys}\regsvr32.exe'), '/s /u "' + ExpectedPath + '"', '', SW_HIDE, ewWaitUntilTerminated, Code)) or (Code <> 0) then
        Result := 'Could not unregister the previous CamRelay virtual camera. Close camera applications and uninstall the older CamRelay first.';
    end;
  end;
end;
