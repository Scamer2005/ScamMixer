; ScamMixer Inno Setup 6 Installer Script
; Produces a single user-friendly Windows x64 EXE installer with UAC elevation,
; Virtual Audio Driver setup, Start Menu entry, and safe uninstallation.

#define MyAppName "ScamMixer"
#define MyAppVersion "1.0.0"
#define MyAppPublisher "ScamMixer Open Audio"
#define MyAppExeName "ScamMixer.exe"
#define StagingDir "..\dist-package"

[Setup]
AppId={{7E8B63F2-65A1-4D87-A44D-1B1B99E3D7A1}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppPublisher={#MyAppPublisher}
DefaultDirName={autopf}\{#MyAppName}
DefaultGroupName={#MyAppName}
AllowNoIcons=yes
LicenseFile=..\LICENSE
OutputDir=..\dist-installer
OutputBaseFilename=ScamMixer-Setup-{#MyAppVersion}-win-x64
Compression=lzma2/ultra64
SolidCompression=yes
WizardStyle=modern
PrivilegesRequired=admin
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
UninstallDisplayIcon={app}\{#MyAppExeName}

[Languages]
Name: "german"; MessagesFile: "compiler:Languages\German.isl"
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked
Name: "installdriver"; Description: "Virtuellen Audiotreiber (ScamMixer Input / ScamMixer Out) installieren"; GroupDescription: "Audiotreiber:"; Flags: checkedonce

[Files]
Source: "{#StagingDir}\app\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#StagingDir}\driver\*"; DestDir: "{app}\driver"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "..\driver\scripts\Install-Driver.ps1"; DestDir: "{app}\driver\scripts"; Flags: ignoreversion
Source: "..\driver\scripts\Uninstall-Driver.ps1"; DestDir: "{app}\driver\scripts"; Flags: ignoreversion

[Icons]
Name: "{group}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"
Name: "{group}\{cm:UninstallProgram,{#MyAppName}}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; Tasks: desktopicon

[Run]
Filename: "powershell.exe"; Parameters: "-NoProfile -ExecutionPolicy Bypass -File ""{app}\driver\scripts\Install-Driver.ps1"" -DriverDir ""{app}\driver"""; Tasks: installdriver; Flags: runhidden waituntilterminated; StatusMsg: "Installiere virtuellen Audiotreiber..."
Filename: "{app}\{#MyAppExeName}"; Description: "{cm:LaunchProgram,{#StringChange(MyAppName, '&', '&&')}}"; Flags: nowait postinstall skipifsilent

[UninstallRun]
Filename: "powershell.exe"; Parameters: "-NoProfile -ExecutionPolicy Bypass -File ""{app}\driver\scripts\Uninstall-Driver.ps1"""; Flags: runhidden waituntilterminated; RunOnceId: "RemoveScamMixerDriver"

[Code]
procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  ConfigDir: string;
begin
  if CurUninstallStep = usPostUninstall then
  begin
    ConfigDir := ExpandConstant('{userappdata}\ScamMixer');
    if DirExists(ConfigDir) then
    begin
      if MsgBox('Möchten Sie Ihre persönlichen ScamMixer-Einstellungen (' + ConfigDir + ') ebenfalls löschen?' + #13#10 +
                'Wählen Sie Nein, um Ihre Gerätezuweisungen für eine spätere Neuinstallation zu behalten.',
                mbConfirmation, MB_YESNO or MB_DEFBUTTON2) = IDYES then
      begin
        DelTree(ConfigDir, True, True, True);
      end;
    end;
  end;
end;
