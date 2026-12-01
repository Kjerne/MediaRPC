; Inno Setup 6 script for the C++/Qt build of MediaRPC (modelled on F1DockTimers'
; packaging\installer.iss). Per-user install, no admin rights needed.
;
;   ISCC.exe /DAppVersion=2.0.0 installer\MediaRPC.iss     (installer\build-installer.ps1 does this)
;
; Expects the staged app folder in StageDir (default CPort\build-installer\stage\MediaRPC\:
; MediaRPC.exe, Qt DLLs, plugins, MSVC runtime) and writes MediaRPC-<version>-setup.exe to OutDir
; (default CPort\build-installer\). That file name is what the in-app updater looks for
; (src\update\update_rules.cpp, pickAsset).
;
; The updater runs this setup with /SILENT /SUPPRESSMSGBOXES /NORESTART /CLOSEAPPLICATIONS, and the
; [Run] entry with skipifnotsilent starts the new version again afterwards.
;
; Settings: the app reads .env next to the exe (portable) or %APPDATA%\MediaRPC\.env. No .env is
; installed, so an installed copy uses %APPDATA%\MediaRPC, the same folder as the Python build.
#ifndef AppVersion
  #define AppVersion "2.0.0"
#endif
; Tests can build a copy under another id and name (/DTestBuild /DAppId=... /DName=MediaRPCTest),
; with its own folder, shortcut and Run value, that never touches a real install.
#ifndef AppId
  #define AppId "{{EBAFD6A0-4FF3-4304-B4E3-EDEA151A78EB}"
#endif
#ifndef Name
  #define Name "MediaRPC"
#endif
#ifndef StageDir
  #define StageDir "..\build-installer\stage\MediaRPC"
#endif
#ifndef OutDir
  #define OutDir "..\build-installer"
#endif

[Setup]
AppId={#AppId}
AppName={#Name}
AppVersion={#AppVersion}
AppPublisher=Kjerne
AppPublisherURL=https://github.com/Kjerne/MediaRPC
AppSupportURL=https://github.com/Kjerne/MediaRPC/issues
AppUpdatesURL=https://github.com/Kjerne/MediaRPC/releases
AppCopyright=Copyright (c) 2026 Kjerne
VersionInfoCompany=Kjerne
VersionInfoDescription=MediaRPC Setup
VersionInfoVersion={#AppVersion}
; Programs\MediaRPC is also how the updater recognises an installed copy (installKind).
DefaultDirName={localappdata}\Programs\{#Name}
DefaultGroupName={#Name}
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
OutputDir={#OutDir}
OutputBaseFilename=MediaRPC-{#AppVersion}-setup
SetupIconFile=..\..\mediarpc\Images\MediaRPC_Active.ico
UninstallDisplayIcon={app}\MediaRPC.exe
Compression=lzma2/max
SolidCompression=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
WizardStyle=modern
; Backstop only: [Code] below already asks a running MediaRPC to quit before files are touched.
CloseApplications=yes
; TODO: add LicenseFile= once the repository has a LICENSE.

[Tasks]
Name: "autostart"; Description: "Start with Windows"; GroupDescription: "Options:"
Name: "desktopicon"; Description: "Desktop shortcut"; GroupDescription: "Options:"; Flags: unchecked

[Files]
Source: "{#StageDir}\*"; DestDir: "{app}"; Flags: recursesubdirs ignoreversion

[Icons]
Name: "{autoprograms}\{#Name}"; Filename: "{app}\MediaRPC.exe"
Name: "{autodesktop}\{#Name}"; Filename: "{app}\MediaRPC.exe"; Tasks: desktopicon

[Registry]
; Same Run value name the Python build's "Start with Windows" uses (mediarpc\autostart.py), so the
; installed copy takes over that entry instead of starting a second app. Only written (and so only
; removed on uninstall) when the autostart task was picked.
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "{#Name}"; \
    ValueData: """{app}\MediaRPC.exe"""; Tasks: autostart; Flags: uninsdeletevalue
; The app's QSettings "Kjerne/MediaRPC" (window state, updater last-check time).
Root: HKCU; Subkey: "Software\Kjerne\{#Name}"; Flags: uninsdeletekey

; A test build (/DTestBuild) never starts or ends a running MediaRPC.
#ifndef TestBuild
[Run]
Filename: "{app}\MediaRPC.exe"; Description: "Launch MediaRPC"; Flags: nowait postinstall skipifsilent
; In-app updates install silently: start the new version again afterwards.
Filename: "{app}\MediaRPC.exe"; Flags: nowait skipifnotsilent

[Code]
// A running MediaRPC holds its exe and DLLs open, so end it before files are replaced (install,
// upgrade) or removed (uninstall). "MediaRPC.exe --quit" asks the running app over its
// single-instance socket to quit and waits up to 15 s for it (exit 0 = gone or nothing running,
// 1 = still running). The exit code alone is not trusted: a hung app stops answering its socket,
// which --quit also reads as "gone". So afterwards the processes are checked by path (WMI), and
// any copy still running from {app} is ended by force. Only that copy: a MediaRPC.exe started
// from anywhere else (the Python 1.x build has the same exe name) is left alone.

// Process ids of the MediaRPC.exe processes running from Exe.
function CopiesOf(const Exe: String): TArrayOfInteger;
var
  Wmi, Procs, P: Variant;
  I, N: Integer;
begin
  SetArrayLength(Result, 0);
  try
    Wmi := CreateOleObject('WbemScripting.SWbemLocator');
    Wmi := Wmi.ConnectServer('.', 'root\CIMV2');
    Procs := Wmi.ExecQuery('SELECT ProcessId, ExecutablePath FROM Win32_Process WHERE Name = ''MediaRPC.exe''');
    for I := 0 to Procs.Count - 1 do begin
      P := Procs.ItemIndex(I);
      if not VarIsNull(P.ExecutablePath) then
        if CompareText(P.ExecutablePath, Exe) = 0 then begin
          N := GetArrayLength(Result);
          SetArrayLength(Result, N + 1);
          Result[N] := P.ProcessId;
        end;
    end;
  except
    Log('Process check failed: ' + GetExceptionMessage);
  end;
end;

// Waits up to Ms milliseconds for every copy running from Exe to exit.
function WaitGone(const Exe: String; Ms: Integer): Boolean;
begin
  Result := GetArrayLength(CopiesOf(Exe)) = 0;
  while (not Result) and (Ms > 0) do begin
    Sleep(250);
    Ms := Ms - 250;
    Result := GetArrayLength(CopiesOf(Exe)) = 0;
  end;
end;

procedure QuitRunningApp();
var
  Exe: String;
  Pids: TArrayOfInteger;
  I, Rc: Integer;
begin
  Exe := ExpandConstant('{app}\MediaRPC.exe');
  if not FileExists(Exe) then Exit;   // first install: nothing installed yet, nothing to quit
  Log('Asking a running MediaRPC to quit: "' + Exe + '" --quit');
  if Exec(Exe, '--quit', '', SW_HIDE, ewWaitUntilTerminated, Rc) then
    Log(Format('--quit exit code: %d', [Rc]))
  else
    Log('--quit could not be started: ' + SysErrorMessage(Rc));
  if WaitGone(Exe, 3000) then begin
    Log('MediaRPC is not running from {app}');
    Exit;
  end;
  Pids := CopiesOf(Exe);
  for I := 0 to GetArrayLength(Pids) - 1 do begin
    Log(Format('MediaRPC (pid %d) still running from {app}: ending it', [Pids[I]]));
    Exec(ExpandConstant('{sys}\taskkill.exe'), Format('/F /PID %d', [Pids[I]]), '', SW_HIDE,
         ewWaitUntilTerminated, Rc);
  end;
  if WaitGone(Exe, 5000) then Sleep(500)   // let Windows release the files
  else Log('MediaRPC is still running: files in use are left to the Restart Manager');
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  QuitRunningApp();
  Result := '';
end;

function InitializeUninstall(): Boolean;
begin
  QuitRunningApp();
  Result := True;
end;
#endif
