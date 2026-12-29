; Inno Setup 7. WindowsRelease.cmake supplies the clean portable payload.
[Setup]
AppId=local.origin.v2
AppName=Origin 2
AppVersion={#OriginVersion}
VersionInfoVersion={#OriginVersion}.0
SetupArchitecture=x64
MinVersion=10.0.17763
PrivilegesRequired=lowest
DefaultDirName={userpf}\Origin 2
DefaultGroupName=Origin 2
DisableProgramGroupPage=yes
AllowNoIcons=yes
UninstallDisplayIcon={app}\Origin 2.exe
SetupIconFile=..\assets\Origin.ico
WizardStyle=modern dynamic
Compression=lzma2
SolidCompression=yes
RestartApplications=no

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
Source: "{#Payload}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs

[Icons]
Name: "{group}\Origin 2"; Filename: "{app}\Origin 2.exe"
Name: "{autodesktop}\Origin 2"; Filename: "{app}\Origin 2.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\Origin 2.exe"; Description: "{cm:LaunchProgram,Origin 2}"; Flags: nowait postinstall skipifsilent
Filename: "{app}\Origin 2.exe"; Flags: nowait skipifnotsilent; Check: IsOriginUpdate

[Code]
function IsOriginUpdate: Boolean;
begin
  Result := ExpandConstant('{param:ORIGINUPDATE|0}') = '1';
end;
