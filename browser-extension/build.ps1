# Builds the extension packages from the one source folder (firefox/).
#   dist\mediarpc-browser-bridge-firefox-<ver>.zip addons.mozilla.org upload (unsigned)
# Chrome / Edge is parked (not shipped yet): only with -Chrome
#   dist\chrome\                                  unpacked, for chrome://extensions "Load unpacked"
#   dist\mediarpc-browser-bridge-chrome-<ver>.zip  Chrome Web Store / Edge Add-ons upload
# Chrome uses chrome\manifest.json (MV3); every other file is shared.
param([switch]$Chrome)
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
$src  = Join-Path $here 'firefox'
$dist = Join-Path $here 'dist'

$ffVer = (Get-Content (Join-Path $src 'manifest.json') -Raw | ConvertFrom-Json).version
$crVer = (Get-Content (Join-Path $here 'chrome\manifest.json') -Raw | ConvertFrom-Json).version
if ($ffVer -ne $crVer) { throw "Version mismatch: firefox $ffVer, chrome $crVer. Bump both manifests." }

if (Test-Path $dist) { Remove-Item $dist -Recurse -Force }
New-Item -ItemType Directory $dist | Out-Null


Add-Type -AssemblyName System.IO.Compression.FileSystem
function New-Zip($from, $to) {
    # Forward-slash entry names: AMO rejects backslashes from Compress-Archive on PS 5.1.
    $zip = [IO.Compression.ZipFile]::Open($to, 'Create')
    try {
        Get-ChildItem $from -Recurse -File | ForEach-Object {
            $rel = $_.FullName.Substring($from.Length + 1).Replace('\', '/')
            [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, $_.FullName, $rel)
        }
    } finally { $zip.Dispose() }
}
New-Zip $src (Join-Path $dist "mediarpc-browser-bridge-firefox-$ffVer.zip")

if ($Chrome) {
    # Chrome: shared files + MV3 manifest.
    $chromeDir = Join-Path $dist 'chrome'
    New-Item -ItemType Directory $chromeDir | Out-Null
    Get-ChildItem $src | Where-Object { $_.Name -ne 'manifest.json' } | Copy-Item -Destination $chromeDir -Recurse
    Copy-Item (Join-Path $here 'chrome\manifest.json') $chromeDir
    New-Zip $chromeDir (Join-Path $dist "mediarpc-browser-bridge-chrome-$crVer.zip")
    "Unpacked Chrome build: $chromeDir"
}

Get-ChildItem $dist -File | ForEach-Object { '{0}  {1:N0} KB' -f $_.Name, ($_.Length / 1KB) }
