# Builds the release files of the C++/Qt port (modelled on F1DockTimers' packaging\build.ps1), all
# under CPort\build-installer\ (its own build dir, so it never touches CPort\build, which may be a
# running Debug copy, or CPort\build-release):
#   build-installer\                           the Release build (exe + windeployqt output)
#   build-installer\stage\MediaRPC\            the app folder (what the installer installs)
#   build-installer\MediaRPC-<version>-setup.exe   the installer (needs Inno Setup 6)
#
#   powershell -ExecutionPolicy Bypass -File installer\build-installer.ps1 [-SkipBuild]
#
# Run from a normal PowerShell: build.bat sets up MSVC itself. Version comes from src\version.h.
param([switch]$SkipBuild)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot   # CPort
Set-Location $root

$bdir = 'build-installer'
if (-not $SkipBuild) {
    # Full path: cmd does not find build.bat in the current dir when NoDefaultCurrentDirectoryInExePath is set.
    & cmd /c "`"$root\build.bat`" Release $bdir"
    if ($LASTEXITCODE -ne 0) { throw 'build failed' }
}

$version = (Select-String -Path src\version.h -Pattern 'MRPC_VERSION_STR "([0-9.]+)"').Matches[0].Groups[1].Value
if (-not $version) { throw 'Could not read MRPC_VERSION_STR from src\version.h' }
$out = Join-Path $root $bdir
$app = Join-Path $out 'stage\MediaRPC'
if (-not (Test-Path (Join-Path $out 'MediaRPC.exe'))) { throw "No MediaRPC.exe in $bdir (run without -SkipBuild)" }

# Stage only what the app needs: the exe and what windeployqt put next to it (no obj/pdb/ninja files).
if (Test-Path $app) { Remove-Item $app -Recurse -Force }
New-Item -ItemType Directory -Force $app | Out-Null
Copy-Item (Join-Path $out 'MediaRPC.exe'), (Join-Path $out 'Qt6*.dll') $app
foreach ($dir in 'platforms', 'imageformats', 'tls', 'styles', 'networkinformation', 'generic', 'iconengines') {
    $d = Join-Path $out $dir
    if (Test-Path $d) { Copy-Item $d (Join-Path $app $dir) -Recurse }
}
# The Plezy lookup reads Plex's SQLite database (QSQLITE). Only that driver: windeployqt also copies
# the Mimer/ODBC/PostgreSQL drivers, which the app never loads.
$sqlite = Join-Path $out 'sqldrivers\qsqlite.dll'
if (-not (Test-Path $sqlite)) { throw 'sqldrivers\qsqlite.dll missing from the build' }
New-Item -ItemType Directory -Force (Join-Path $app 'sqldrivers') | Out-Null
Copy-Item $sqlite (Join-Path $app 'sqldrivers')

# The Microsoft C++ runtime next to the exe (app-local), so no separate redistributable install.
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
$crt = Get-ChildItem (Join-Path $vs 'VC\Redist\MSVC') -Directory | Sort-Object Name -Descending |
    ForEach-Object { Join-Path $_.FullName 'x64\Microsoft.VC143.CRT' } | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $crt) { throw 'Visual C++ redistributable files not found' }
foreach ($dll in 'vcruntime140.dll', 'vcruntime140_1.dll', 'msvcp140.dll', 'msvcp140_1.dll', 'msvcp140_2.dll') {
    Copy-Item (Join-Path $crt $dll) $app
}
Write-Host "App folder: $bdir\stage\MediaRPC\MediaRPC.exe"

$iscc = @("${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe", "$env:ProgramFiles\Inno Setup 6\ISCC.exe",
          "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe") | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $iscc) { throw 'Inno Setup 6 not found (winget install JRSoftware.InnoSetup).' }
& $iscc /Q "/DAppVersion=$version" "/DStageDir=$app" "/DOutDir=$out" installer\MediaRPC.iss
if ($LASTEXITCODE -ne 0) { throw 'Inno Setup failed' }
Write-Host "Installer:  $bdir\MediaRPC-$version-setup.exe"
