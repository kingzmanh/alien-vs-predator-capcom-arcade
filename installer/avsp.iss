; Alien vs. Predator - PC native: installer
; Build: ISCC installer\avsp.iss   (output: installer\Output\AvP-PC-Setup.exe)
; The player supplies their own avsp.zip and qsound_hle.zip; setup copies them
; next to the game and builds the game data from them.
; Silent install: AvP-Capcom-Arcade-Setup.exe /VERYSILENT /AVSPZIP="C:\path\avsp.zip" /QSZIP="C:\path\qsound_hle.zip"

#define AppName "Alien vs. Predator (Capcom arcade)"
#define AppVersion "1.0"

[Setup]
AppId={{6B1F3C8E-4D2A-4C1B-9A55-A55B5C000001}
AppName={#AppName}
AppVersion={#AppVersion}
AppPublisher=kingzmanh
DefaultDirName={autopf}\Alien vs. Predator (Capcom arcade)
DefaultGroupName=Alien vs. Predator (Capcom arcade)
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
OutputBaseFilename=AvP-Capcom-Arcade-Setup
SetupIconFile=..\res\avsp.ico
UninstallDisplayIcon={app}\avsp.exe
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
DisableProgramGroupPage=yes

[Tasks]
Name: desktopicon; Description: "Create a desktop shortcut"; GroupDescription: "Shortcuts:"

[Files]
Source: "..\avsp.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\README.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\HOST.bat"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\JOIN.bat"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\SETUP.bat"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\PLAY.bat"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{group}\Alien vs. Predator (Capcom arcade)"; Filename: "{app}\avsp.exe"
Name: "{group}\Read me"; Filename: "{app}\README.md"
Name: "{group}\Uninstall"; Filename: "{uninstallexe}"
Name: "{autodesktop}\Alien vs. Predator (Capcom arcade)"; Filename: "{app}\avsp.exe"; Tasks: desktopicon

[Run]
Filename: "{app}\avsp.exe"; Description: "Play Alien vs. Predator (Capcom arcade) now"; Flags: nowait postinstall skipifsilent

[UninstallDelete]
Type: filesandordirs; Name: "{app}\roms"
Type: files; Name: "{app}\avsp.zip"
Type: files; Name: "{app}\qsound_hle.zip"
Type: files; Name: "{app}\avsp.log"
Type: filesandordirs; Name: "{app}\screenshots"

[Code]
var
  RomPage: TInputFileWizardPage;

function InitializeSetup: Boolean;
begin
  Result := True;
  { a silent install must be told where the ROM zips are, or it stops here }
  if WizardSilent and not (FileExists(ExpandConstant('{param:AVSPZIP|}')) and FileExists(ExpandConstant('{param:QSZIP|}'))) then begin
    Log('Silent install needs /AVSPZIP= and /QSZIP= pointing at the ROM zip files.');
    Result := False;
  end;
end;

procedure InitializeWizard;
begin
  RomPage := CreateInputFilePage(wpSelectDir,
    'Your arcade ROM files',
    'The game is built from your own copy of the arcade ROMs.',
    'Pick the two ZIP files. They are copied into the game folder and turned into the game''s data during setup.');
  RomPage.Add('Alien vs. Predator (avsp.zip):', 'ZIP files|*.zip|All files|*.*', '.zip');
  RomPage.Add('QSound sound chip (qsound_hle.zip):', 'ZIP files|*.zip|All files|*.*', '.zip');
  RomPage.Values[0] := ExpandConstant('{param:AVSPZIP|}');
  RomPage.Values[1] := ExpandConstant('{param:QSZIP|}');
end;

function NextButtonClick(CurPageID: Integer): Boolean;
begin
  Result := True;
  if CurPageID = RomPage.ID then begin
    Log('ROM files: [' + RomPage.Values[0] + '] [' + RomPage.Values[1] + ']');
    if not FileExists(RomPage.Values[0]) then begin
      MsgBox('Please pick avsp.zip (the Alien vs. Predator ROM set).', mbError, MB_OK);
      Result := False;
    end else if not FileExists(RomPage.Values[1]) then begin
      MsgBox('Please pick qsound_hle.zip (the QSound sound chip ROM).', mbError, MB_OK);
      Result := False;
    end;
  end;
end;

procedure CurStepChanged(CurStep: TSetupStep);
var
  Code: Integer;
  App: String;
begin
  if CurStep = ssPostInstall then begin
    App := ExpandConstant('{app}');
    if CompareText(RomPage.Values[0], App + '\avsp.zip') <> 0 then
      FileCopy(RomPage.Values[0], App + '\avsp.zip', False);
    if CompareText(RomPage.Values[1], App + '\qsound_hle.zip') <> 0 then
      FileCopy(RomPage.Values[1], App + '\qsound_hle.zip', False);
    WizardForm.StatusLabel.Caption := 'Building the game data from your ROM files...';
    if not Exec(App + '\avsp.exe', '--import avsp.zip qsound_hle.zip roms', App, SW_HIDE, ewWaitUntilTerminated, Code) or (Code <> 0) then
      MsgBox('The game data could not be built from these files.' + #13#10 +
             'Make sure avsp.zip is the Alien vs. Predator set. The game will ask for the files again when it starts.', mbError, MB_OK);
  end;
end;
