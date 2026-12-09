; Installer for Model Preview: STL, 3MF and STEP previews and thumbnails in File Explorer.
; Build with package.cmd (it builds the binaries first), or: ISCC.exe installer\ModelPreview.iss

#define AppName "Model Preview"
#define Build "..\build"
; Set in CMakeLists.txt (project VERSION) and read back from the built DLL.
#define AppVersion GetStringFileInfo(Build + "\ModelPreview.dll", "ProductVersion")
#define RepoUrl "https://github.com/LuckyBelly/model-preview"

[Setup]
AppId={{6F3A8E52-4C1D-4B7A-9E0B-2D5C8A71F3E4}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher=Chainreactor
AppPublisherURL={#RepoUrl}
AppSupportURL={#RepoUrl}/issues
AppUpdatesURL={#RepoUrl}/releases
AppCopyright=© 2026 Chainreactor. MIT licence.
VersionInfoCompany=Chainreactor
VersionInfoDescription={#AppName} setup
VersionInfoVersion={#AppVersion}
VersionInfoProductName={#AppName}
SetupIconFile=brand\ModelPreview.ico
UninstallDisplayIcon={app}\ModelPreview.ico
; Inno Setup picks the image closest to the display scale.
WizardImageFile=brand\wizard-large-0.bmp,brand\wizard-large-1.bmp,brand\wizard-large-2.bmp,brand\wizard-large-3.bmp
WizardSmallImageFile=brand\wizard-small-0.bmp,brand\wizard-small-1.bmp,brand\wizard-small-2.bmp,brand\wizard-small-3.bmp
DefaultDirName={autopf}\Model Preview
DisableProgramGroupPage=yes
DisableDirPage=yes
PrivilegesRequired=admin
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
OutputDir=..\dist
OutputBaseFilename=ModelPreviewSetup-{#AppVersion}
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
UninstallDisplayName={#AppName} (STL, 3MF, STEP previews)
; Explorer itself never loads our DLL (the handlers run in prevhost.exe and the thumbnail host,
; which PrepareToInstall stops), so there is no need to close or restart Explorer.
CloseApplications=no
RestartApplications=no

[Files]
Source: "{#Build}\ModelPreview.dll"; DestDir: "{app}"; Flags: ignoreversion regserver restartreplace uninsrestartdelete
Source: "{#Build}\StepMesher.exe"; DestDir: "{app}"; Flags: ignoreversion restartreplace uninsrestartdelete
Source: "{#Build}\*.dll"; Excludes: "ModelPreview.dll"; DestDir: "{app}"; Flags: ignoreversion restartreplace uninsrestartdelete
Source: "..\README.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\LICENSE"; DestDir: "{app}"; DestName: "LICENSE.txt"; Flags: ignoreversion
Source: "brand\ModelPreview.ico"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\third_party\occt\LICENSE_OCCT.txt"; DestDir: "{app}"; Flags: ignoreversion skipifsourcedoesntexist

[Run]
; Runs as the signed-in user, not as administrator, so Explorer comes back unelevated.
Filename: "powershell.exe"; \
  Parameters: "-NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -Command ""Stop-Process -Name explorer -Force; Start-Sleep 2; Get-ChildItem $env:LOCALAPPDATA\Microsoft\Windows\Explorer -Filter thumbcache_*.db | Remove-Item -Force -ErrorAction SilentlyContinue; if (-not (Get-Process explorer -ErrorAction SilentlyContinue)) {{ Start-Process explorer.exe }"""; \
  Description: "Refresh File Explorer now, so models that already have thumbnails get new ones (closes open folder windows)"; \
  Flags: postinstall runasoriginaluser runhidden unchecked

[UninstallDelete]
; The STEP mesh cache of the user who uninstalls.
Type: filesandordirs; Name: "{userappdata}\..\LocalLow\ModelPreview"

[Code]
// Stop the preview and thumbnail host processes that have our DLL loaded, so its files can be
// replaced or removed without a reboot. Explorer restarts them on demand.
procedure StopHandlerHosts();
var
  Code: Integer;
begin
  Exec('powershell.exe',
    '-NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -Command "' +
    'Get-Process prevhost,dllhost -ErrorAction SilentlyContinue | ' +
    'Where-Object { try { $_.Modules.ModuleName -contains ''ModelPreview.dll'' } catch { $false } } | ' +
    'Stop-Process -Force -ErrorAction SilentlyContinue"',
    '', SW_HIDE, ewWaitUntilTerminated, Code);
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  StopHandlerHosts();
  Result := '';
end;

function InitializeUninstall(): Boolean;
begin
  StopHandlerHosts();
  Result := True;
end;

procedure CurPageChanged(CurPageID: Integer);
begin
  if CurPageID = wpFinished then
    WizardForm.FinishedLabel.Caption :=
      'Model Preview is installed.' + #13#10#13#10 +
      'In File Explorer, press Alt+P to show the preview pane, then select an .stl, .3mf or .step file. ' +
      'Drag to rotate, right-drag to pan, scroll to zoom.' + #13#10#13#10 +
      'If previews do not appear straight away, sign out and back in.';
end;
