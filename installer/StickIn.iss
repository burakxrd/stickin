; StickIn setup program (Inno Setup 6).
;
; Puts the package in Program Files, where only administrators can change it,
; and lets setup\install.ps1 and setup\uninstall.ps1 do the work: they are the
; same scripts the zip package uses, so there is one place that registers and
; removes the sign-in option.
;
; CI builds it (.github/workflows/build.yml):
;   ISCC /DAppVersion=1.2.3 /DPackageDir=<folder with the package> installer\StickIn.iss

#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif
#ifndef PackageDir
  #define PackageDir "..\dist"
#endif
; 1.2.3-beta -> 1.2.3 for the file version.
#define NumericVersion Pos("-", AppVersion) > 0 ? Copy(AppVersion, 1, Pos("-", AppVersion) - 1) : AppVersion

[Setup]
AppId={{A84E3C57-0B6D-4F0E-9C5B-7E1D52F6A913}
AppName=StickIn
AppVersion={#AppVersion}
AppVerName=StickIn {#AppVersion}
AppPublisher=burakxrd
AppPublisherURL=https://github.com/burakxrd/stickin
AppSupportURL=https://github.com/burakxrd/stickin/issues
VersionInfoVersion={#NumericVersion}
; Same product name and version as StickIn.dll and StickInKey.exe (see
; src/shared/Version.rc2); code signing services check that they match.
VersionInfoTextVersion={#AppVersion}
VersionInfoProductName=StickIn
VersionInfoProductTextVersion={#AppVersion}
VersionInfoCopyright=Copyright (c) 2026 burakxrd. MIT License.
VersionInfoOriginalFileName=StickIn-{#AppVersion}-x64-setup.exe
VersionInfoDescription=StickIn setup
DefaultDirName={autopf}\StickIn
; Always Program Files: files there run as administrator later.
DisableDirPage=yes
UsePreviousAppDir=no
DisableProgramGroupPage=yes
DisableWelcomePage=no
PrivilegesRequired=admin
; The sign-in screen on ARM64 Windows cannot load the x64 DLL.
ArchitecturesAllowed=x64os
ArchitecturesInstallIn64BitMode=x64os
MinVersion=10.0
LicenseFile={#PackageDir}\LICENSE
OutputBaseFilename=StickIn-{#AppVersion}-x64-setup
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
SetupIconFile=..\assets\stickin.ico
WizardImageFile=..\assets\wizard-100.bmp,..\assets\wizard-150.bmp,..\assets\wizard-200.bmp
WizardSmallImageFile=..\assets\wizard-small-100.bmp,..\assets\wizard-small-150.bmp,..\assets\wizard-small-200.bmp
SetupLogging=yes
UninstallDisplayName=StickIn
UninstallDisplayIcon={app}\StickInKey.exe

[Languages]
Name: "en"; MessagesFile: "compiler:Default.isl"
Name: "tr"; MessagesFile: "compiler:Languages\Turkish.isl"

[CustomMessages]
en.KeyTool=StickIn key tool
tr.KeyTool=StickIn anahtar aracı
en.TaskRestorePoint=Create a system restore point first (turns on System Restore if it is off)
tr.TaskRestorePoint=Önce sistem geri yükleme noktası oluştur (Sistem Geri Yükleme kapalıysa açılır)
en.TaskGroup=Safety:
tr.TaskGroup=Güvenlik:
en.MakingRestorePoint=Creating the restore point. This can take a minute...
tr.MakingRestorePoint=Geri yükleme noktası oluşturuluyor. Bu bir dakika sürebilir...
en.Registering=Adding the sign-in option...
tr.Registering=Oturum açma seçeneği ekleniyor...
en.RestorePointFailed=The restore point could not be created.%n%n%1%n%nInstall without a restore point?
tr.RestorePointFailed=Geri yükleme noktası oluşturulamadı.%n%n%1%n%nGeri yükleme noktası olmadan kurulsun mu?
en.RestorePointStopped=The restore point could not be created. Nothing was installed.
tr.RestorePointStopped=Geri yükleme noktası oluşturulamadı. Hiçbir şey kurulmadı.
en.ProviderFailed=The sign-in option could not be added. Signing in with your password or PIN works as before.%n%n%1
tr.ProviderFailed=Oturum açma seçeneği eklenemedi. Parola veya PIN ile giriş eskisi gibi çalışır.%n%n%1
en.FinishedFailed=The files were copied, but the sign-in option could not be added. Run this setup again, or uninstall it in Windows Settings.
tr.FinishedFailed=Dosyalar kopyalandı ama oturum açma seçeneği eklenemedi. Kurulumu yeniden çalıştırın veya Windows Ayarları'ndan kaldırın.
en.FinishedOk=The sign-in option is ready. Make a USB key, then lock the PC (Win+L) to try it. Without the key, sign in with your PIN or password as before.%n%nTo make a key later: Start menu > StickIn key tool.
tr.FinishedOk=Oturum açma seçeneği hazır. USB anahtar oluşturun, sonra denemek için bilgisayarı kilitleyin (Win+L). Anahtar yoksa eskisi gibi PIN veya parolayla girin.%n%nAnahtarı sonra oluşturmak için: Başlat menüsü > StickIn anahtar aracı.
en.MakeKeyNow=Make a USB key now (plug in the USB stick first)
tr.MakeKeyNow=Şimdi USB anahtar oluştur (önce USB belleği takın)
en.UninstallFailed=StickIn could not be removed completely, so it stays in the list of installed apps. Try again after a restart.%n%n%1
tr.UninstallFailed=StickIn tamamen kaldırılamadı, bu yüzden yüklü uygulamalar listesinde kalıyor. Yeniden başlattıktan sonra tekrar deneyin.%n%n%1

[Tasks]
Name: "restorepoint"; Description: "{cm:TaskRestorePoint}"; GroupDescription: "{cm:TaskGroup}"; Check: NoRestorePointYet

[Files]
Source: "{#PackageDir}\StickIn.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#PackageDir}\StickInKey.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#PackageDir}\install.ps1"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#PackageDir}\uninstall.ps1"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#PackageDir}\stickin-off.cmd"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#PackageDir}\LICENSE"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#PackageDir}\THIRD-PARTY-NOTICES.txt"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{commonprograms}\{cm:KeyTool}"; Filename: "{app}\StickInKey.exe"

[Run]
; runascurrentuser: the tool needs the administrator rights that Setup has.
Filename: "{app}\StickInKey.exe"; Description: "{cm:MakeKeyNow}"; Flags: postinstall nowait skipifsilent runascurrentuser; Check: ProviderReady

[Code]
const
  // Setup's exit code when the files are there but the sign-in option is not.
  ExitProviderFailed = 20;

var
  ProviderDone: Boolean;

function NoRestorePointYet: Boolean;
begin
  // install.ps1 leaves this note; it makes one restore point per PC.
  Result := not RegValueExists(HKEY_LOCAL_MACHINE, 'SOFTWARE\StickIn', 'RestorePointCreated');
end;

function ProviderReady: Boolean;
begin
  Result := ProviderDone;
end;

// Runs one of the package's scripts hidden. Returns its exit code (-1 if it
// did not start) and its last lines, which say what went wrong.
function RunScript(const Script, Params: String; var LastLines: String): Integer;
var
  Output: TExecOutput;
  Code, I, First: Integer;
begin
  Result := -1;
  LastLines := '';
  try
    if ExecAndCaptureOutput(ExpandConstant('{sys}\WindowsPowerShell\v1.0\powershell.exe'),
         '-NoProfile -NonInteractive -ExecutionPolicy Bypass -File "' + Script + '" -Quiet ' + Params,
         '', SW_SHOWNORMAL, ewWaitUntilTerminated, Code, Output) then
      Result := Code
    else
      LastLines := SysErrorMessage(Code);
  except
    LastLines := GetExceptionMessage;
  end;

  for I := 0 to GetArrayLength(Output.StdOut) - 1 do
    Log('  ' + Output.StdOut[I]);
  for I := 0 to GetArrayLength(Output.StdErr) - 1 do
    Log('  (stderr) ' + Output.StdErr[I]);
  Log(Format('%s %s: exit code %d', [ExtractFileName(Script), Params, Result]));

  First := GetArrayLength(Output.StdOut) - 3;
  if First < 0 then
    First := 0;
  for I := First to GetArrayLength(Output.StdOut) - 1 do
    if Trim(Output.StdOut[I]) <> '' then
      LastLines := LastLines + Trim(Output.StdOut[I]) + #13#10;
  LastLines := Trim(LastLines);
end;

// Before any file is copied, so that the restore point is from before.
function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  Lines: String;
begin
  Result := '';
  if not WizardIsTaskSelected('restorepoint') then
    exit;
  WizardForm.PreparingLabel.Caption := CustomMessage('MakingRestorePoint');
  WizardForm.PreparingLabel.Visible := True;
  WizardForm.Refresh;
  ExtractTemporaryFile('install.ps1');
  if RunScript(ExpandConstant('{tmp}\install.ps1'), '-Step RestorePoint', Lines) <> 0 then
    if SuppressibleMsgBox(FmtMessage(CustomMessage('RestorePointFailed'), [Lines]),
         mbConfirmation, MB_YESNO or MB_DEFBUTTON2, IDNO) <> IDYES then
      Result := CustomMessage('RestorePointStopped');
end;

procedure CurStepChanged(CurStep: TSetupStep);
var
  Lines: String;
begin
  if CurStep <> ssPostInstall then
    exit;
  WizardForm.StatusLabel.Caption := CustomMessage('Registering');
  WizardForm.StatusLabel.Refresh;
  ProviderDone := RunScript(ExpandConstant('{app}\install.ps1'), '-Step Provider', Lines) = 0;
  if not ProviderDone then
    SuppressibleMsgBox(FmtMessage(CustomMessage('ProviderFailed'), [Lines]), mbCriticalError, MB_OK, IDOK);
end;

procedure CurPageChanged(CurPageID: Integer);
begin
  if CurPageID <> wpFinished then
    exit;
  if ProviderDone then
    WizardForm.FinishedLabel.Caption := CustomMessage('FinishedOk')
  else begin
    WizardForm.FinishedLabel.Caption := CustomMessage('FinishedFailed');
    if WizardForm.RunList.Items.Count > 0 then
      WizardForm.RunList.Checked[0] := False;
    WizardForm.RunList.Visible := False;
  end;
end;

function GetCustomSetupExitCode: Integer;
begin
  if ProviderDone then
    Result := 0
  else
    Result := ExitProviderFailed;
end;

// The sign-in screen may still hold the DLL. It is not registered any more;
// give it another name and let Windows delete it at the next start. The new
// name matters: if StickIn is installed again before the restart, the new
// StickIn.dll must not be the file that gets deleted.
procedure DeleteDllsAtRestart;
var
  Sys, Target: String;
  Found: TFindRec;
begin
  Sys := ExpandConstant('{sys}\');
  if FileExists(Sys + 'StickIn.dll') then
  begin
    Target := Sys + 'StickIn.dll.' + GetDateTimeString('yyyymmddhhnnss', #0, #0) + '.old';
    if not RenameFile(Sys + 'StickIn.dll', Target) then
      Log('StickIn.dll could not be renamed.');
  end;
  if FindFirst(Sys + 'StickIn.dll.*old', Found) then
  try
    repeat
      try
        RestartReplace(Sys + Found.Name, '');
        Log(Found.Name + ' goes at the next restart.');
      except
        Log(GetExceptionMessage);
      end;
    until not FindNext(Found);
  finally
    FindClose(Found);
  end;
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  Lines: String;
begin
  if CurUninstallStep <> usUninstall then
    exit;
  // Before the files go: the script needs StickInKey.exe to remove the stored
  // passwords. If that fails, everything stays so it can be tried again.
  if RunScript(ExpandConstant('{app}\uninstall.ps1'), '', Lines) <> 0 then
  begin
    SuppressibleMsgBox(FmtMessage(CustomMessage('UninstallFailed'), [Lines]), mbCriticalError, MB_OK, IDOK);
    Abort;
  end;
  DeleteDllsAtRestart;
end;
