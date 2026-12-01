# Package the Windows client for players: MAngband-client-<version>.zip
#
#   powershell -ExecutionPolicy Bypass -File dist\client\package-client.ps1
#
# Build mangclient.exe first (Release). The zip holds one folder,
# "MAngband", with:
#   mangclient.exe              the build in the repo root
#   mangclient.ini              dist\client\mangclient.ini: a template with
#                               no name, password or server (never the
#                               repo's own mangclient.INI, which has yours)
#   README.txt                  dist\client\README.txt, {VERSION} filled in
#   lib\pref, lib\xtra          from lib\ (no Makefile.am)
#   lib\user                    from ..\mangband-client-config\lib\user
#                               (our macros, inscriptions, options)
#   lib\bone, lib\file          empty folders the client expects
# Output: dist\client\out\MAngband-client-<major>.<minor>.<build>.zip
param([string]$ConfigRepo)

$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
$root = Split-Path -Parent (Split-Path -Parent $here)
if (-not $ConfigRepo) { $ConfigRepo = Join-Path (Split-Path -Parent $root) 'mangband-client-config' }

# Version: major.minor from c-defines.h, build from common/defines.h
function Get-Define($file, $name) {
    $m = Select-String -Path $file -Pattern "^#define\s+$name\s+(\d+)" | Select-Object -First 1
    if (-not $m) { throw "$name not found in $file" }
    $m.Matches[0].Groups[1].Value
}
$major = Get-Define "$root\src\client\c-defines.h" 'CLIENT_VERSION_MAJOR'
$minor = Get-Define "$root\src\client\c-defines.h" 'CLIENT_VERSION_MINOR'
$build = Get-Define "$root\src\common\defines.h" 'MANGBAND_BUILD'
$version = "$major.$minor.$build"

$exe = Join-Path $root 'mangclient.exe'
# A newer staged build (tools\build-staged.ps1, client running) is the one to ship
$stagedExe = Join-Path $root 'build\staged\mangclient.exe'
if ((Test-Path $stagedExe) -and (-not (Test-Path $exe) -or (Get-Item $stagedExe).LastWriteTime -gt (Get-Item $exe).LastWriteTime)) {
    $exe = $stagedExe
}
if (-not (Test-Path $exe)) { throw "mangclient.exe not built ($exe)" }
if (-not (Test-Path "$ConfigRepo\lib\user")) { throw "client config repo not found ($ConfigRepo)" }

# The template must never carry anyone's login
$creds = Select-String -Path "$here\mangclient.ini" -Pattern '^\s*(nick|pass|host|last_host)\s*='
if ($creds) { throw "dist\client\mangclient.ini sets $($creds[0].Line.Trim()): remove it" }

# Stage
$stage = Join-Path $here 'out\stage'
$dir = Join-Path $stage 'MAngband'
if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
New-Item -ItemType Directory -Force $dir | Out-Null

Copy-Item $exe $dir
Copy-Item "$here\mangclient.ini" $dir
(Get-Content "$here\README.txt") -replace '\{VERSION\}', $version | Set-Content -Encoding ascii "$dir\README.txt"

foreach ($sub in 'pref', 'xtra') {
    Copy-Item -Recurse "$root\lib\$sub" "$dir\lib\$sub"
}
Get-ChildItem -Recurse "$dir\lib" -Filter 'Makefile.am' | Remove-Item -Force
Copy-Item -Recurse "$ConfigRepo\lib\user" "$dir\lib\user"
Get-ChildItem -Recurse "$dir\lib\user" -Filter 'Makefile.am' | Remove-Item -Force
foreach ($sub in 'bone', 'file') {
    New-Item -ItemType Directory -Force "$dir\lib\$sub" | Out-Null
    New-Item -ItemType File -Force "$dir\lib\$sub\delete.me" | Out-Null
}

# Zip
$zip = Join-Path $here "out\MAngband-client-$version.zip"
if (Test-Path $zip) { Remove-Item -Force $zip }
Add-Type -AssemblyName System.IO.Compression.FileSystem
[IO.Compression.ZipFile]::CreateFromDirectory($stage, $zip, [IO.Compression.CompressionLevel]::Optimal, $false)
# A fixed name too, for servers offering the download (WEB_CLIENT_ZIP)
Copy-Item -Force $zip (Join-Path $here 'out/MAngband-client-latest.zip')
Remove-Item -Recurse -Force $stage

$hash = (Get-FileHash -Algorithm SHA256 $zip).Hash.ToLower()
Write-Host "Packaged $zip"
Write-Host "  version $version, $((Get-Item $zip).Length) bytes, sha256 $hash"
