# Scenario harness: a throwaway test server with TEST_COMMANDS on, and
# helpers to play a character on it over the real protocol.
#
# A scenario dot-sources this file, starts a server with the settings it
# needs, logs in a new character, sets up the world with "/test ..." chat
# commands (src/server/test-hooks.c) and checks what happens. The server
# runs from a copy of mangband.cfg on its own port with its own empty save
# folder, and is killed at the end, so real saves are never touched.

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
. (Join-Path $root 'tests\smoke\mang-net.ps1')

$exe = Join-Path $root 'mangband.exe'
$stagedExe = Join-Path $root 'build\staged\mangband.exe'
if ((Test-Path $stagedExe) -and (-not (Test-Path $exe) -or (Get-Item $stagedExe).LastWriteTime -gt (Get-Item $exe).LastWriteTime)) {
    $exe = $stagedExe
}
$work = Join-Path $root 'tests\build'
New-Item -ItemType Directory -Force $work | Out-Null

$script:fails = 0
$script:log = @()
function Check($ok, $what) {
    if ($ok) { Write-Host "  ok   $what" }
    else { Write-Host "  FAIL $what"; $script:fails++ }
}

# Start a server named $name on $port; $settings are extra config lines
# (e.g. 'MULE_TIME_SCALE = 0'). Returns the process.
# ($port must be even: the server uses $port + 1 for its admin console)
function Start-ScenarioServer([string]$name, [int]$port, [string[]]$settings) {
    $cfg = Join-Path $work "$name.cfg"
    (Get-Content (Join-Path $root 'mangband.cfg')) `
        -replace '^TCP_PORT\s*=.*', "TCP_PORT = $port" | Set-Content -Encoding ascii $cfg
    Add-Content -Encoding ascii $cfg ("`nTEST_COMMANDS = true`n" + ($settings -join "`n"))
    foreach ($d in "$name-save", "$name-bone") {
        $dir = Join-Path $work $d
        if (Test-Path $dir) { Remove-Item -Recurse -Force $dir }
        New-Item -ItemType Directory -Force $dir | Out-Null
    }
    $out = Join-Path $work "$name.log"
    $er = Join-Path $work "$name.err"
    $proc = Start-Process -FilePath $exe -WorkingDirectory $root `
        -ArgumentList "-ctests/build/$name.cfg", "-stests/build/$name-save/", "-btests/build/$name-bone/" `
        -RedirectStandardOutput $out -RedirectStandardError $er -PassThru -WindowStyle Hidden
    for ($i = 0; $i -lt 60; $i++) {
        Start-Sleep -Milliseconds 500
        $t = ((Get-Content $out -Raw -ErrorAction SilentlyContinue) + (Get-Content $er -Raw -ErrorAction SilentlyContinue))
        if ($t -match 'Server is running version' -or $proc.HasExited) { break }
    }
    $proc
}

function Stop-ScenarioServer($proc) {
    if ($proc -and -not $proc.HasExited) { Stop-Process -Id $proc.Id -Force }
}

# Log a new character in and walk it into the game (in town)
function New-ScenarioPlayer([int]$port, [string]$name) {
    $c = Connect-Mang $port
    Send-MangLogin $c 0x2100 $name 'test'
    Receive-Mang $c 1500
    Enter-MangGame $c
    $c
}

# Readable lines from what came in, remembered for the report
function Lines([string]$text) {
    $l = @(Get-MangLines $text)
    $script:log += $l
    $l
}

# Run a "/test ..." command; its "TEST ..." answer lines (without "TEST ")
function Test-Cmd($conn, [string]$cmd, [int]$ms = 800) {
    $t = Invoke-MangChat $conn "/test $cmd" $ms
    Lines $t | Where-Object { $_ -match '^.?TEST ' } | ForEach-Object { $_ -replace '^.?TEST ', '' }
}

# The mule's state as a hashtable (from "/test status")
function Get-MuleStatus($conn) {
    $s = @{}
    $line = Test-Cmd $conn 'status' | Where-Object { $_ -match '^mule ' } | Select-Object -First 1
    foreach ($kv in ($line -split ' ')) { if ($kv -match '^(\w+)=(-?\d+)$') { $s[$Matches[1]] = [int]$Matches[2] } }
    $s
}

# Send a game command by key and scheme (e.g. "X/4"); its reply lines
function Cmd($conn, $ids, [string]$key, [byte[]]$fields, [int]$ms = 1500) {
    if (-not $ids.ContainsKey($key)) { throw "no command $key" }
    Lines (Invoke-MangCommand $conn $ids[$key] $fields $ms)
}

# Listen for $ms; the lines that came in
function Listen($conn, [int]$ms) { Lines (Wait-Mang $conn $ms) }

# Command ids from the unit test build (run tests\run-tests.ps1 first)
function Get-Ids {
    $idsExe = Join-Path $work 'test_packet.exe'
    if (-not (Test-Path $idsExe)) { throw "$idsExe missing: run tests\run-tests.ps1 -NoSmoke first" }
    Get-MangCommandIds $idsExe
}
