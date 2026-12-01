# Build the server and client without disturbing running copies.
#
#   powershell -ExecutionPolicy Bypass -File tools\build-staged.ps1            # both
#   powershell -ExecutionPolicy Bypass -File tools\build-staged.ps1 -Client    # client only
#   powershell -ExecutionPolicy Bypass -File tools\build-staged.ps1 -Server    # server only
#
# Builds go to build\staged\ (Release, toolset v143). Then, for each exe:
#   - not running: copied into the repo root at once;
#   - running: left staged, and a hidden watcher (tools\swap-when-free.ps1)
#     copies it in as soon as that program exits. run-server.bat also
#     installs a newer staged server before each start.
# Never kill a running server or client to install a build.
param([switch]$Client, [switch]$Server)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$stage = Join-Path $root 'build\staged'
New-Item -ItemType Directory -Force $stage | Out-Null

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$msb = & $vswhere -latest -products * -find 'MSBuild\**\Bin\MSBuild.exe' | Select-Object -First 1
if (-not $msb) { throw 'MSBuild not found' }

$targets = @()
if (-not $Client -or $Server) { $targets += @{ proj = 'mangband'; exe = 'mangband.exe' } }
if (-not $Server -or $Client) { $targets += @{ proj = 'mangclient'; exe = 'mangclient.exe' } }

$failed = $false
foreach ($t in $targets) {
    $proj = Join-Path $root "build\vs2017\$($t.proj).vcxproj"
    Write-Host "== building $($t.proj)"
    & $msb $proj /p:Configuration=Release /p:Platform=Win32 /p:PlatformToolset=v143 `
        "/p:SolutionDir=$root\build\vs2017\" "/p:OutDir=$stage\" /v:minimal /nologo |
        Where-Object { $_ -match ' error |->' } | ForEach-Object { Write-Host "   $_" }
    if ($LASTEXITCODE -ne 0) { Write-Host "   build FAILED"; $failed = $true; continue }

    $staged = Join-Path $stage $t.exe
    $target = Join-Path $root $t.exe
    $running = Get-Process -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $target }

    if (-not $running) {
        Copy-Item $staged $target -Force
        $pdb = [IO.Path]::ChangeExtension($staged, 'pdb')
        if (Test-Path $pdb) { Copy-Item $pdb ([IO.Path]::ChangeExtension($target, 'pdb')) -Force }
        Write-Host "   installed $($t.exe)"
    }
    else {
        # One watcher per exe: it copies whatever is staged when the program exits
        $lock = Join-Path $stage "$($t.exe).watch"
        $alive = $false
        if (Test-Path $lock) {
            $wpid = [int](Get-Content $lock -ErrorAction SilentlyContinue | Select-Object -First 1)
            $alive = [bool](Get-Process -Id $wpid -ErrorAction SilentlyContinue)
        }
        if (-not $alive) {
            $w = Start-Process powershell -WindowStyle Hidden -PassThru -ArgumentList @(
                '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$PSScriptRoot\swap-when-free.ps1`"",
                '-Staged', "`"$staged`"", '-Target', "`"$target`"", '-Lock', "`"$lock`"")
            Set-Content -Path $lock -Value $w.Id
        }
        Write-Host "   $($t.exe) is running (pid $($running[0].Id)): staged; it will be replaced when it exits"
    }
}
if ($failed) { exit 1 }
exit 0
