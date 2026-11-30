# Server smoke test: start the real mangband.exe for a few seconds and check
# that it
#   - starts with the 2.1.0 data files (lib/edit "V:" lines match),
#   - reports protocol version 2.1.0 (0x2100),
#   - never registers with the public server list, even when the config
#     file asks it to (REPORT_TO_METASERVER = true), and opens no UDP socket,
#   - lets a client log in over the real protocol (mang-net.ps1), drops a
#     client that sends a bad command id without crashing (BUGS.md #17),
#     and turns away clients older than 1.5.0.
#
# It runs on its own port (18396) from a copy of mangband.cfg, and is killed
# without saving, so the real server and its saves are left alone.

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$exe = Join-Path $root 'mangband.exe'
$work = Join-Path $root 'tests\build'
New-Item -ItemType Directory -Force $work | Out-Null
if (-not (Test-Path $exe)) { Write-Host "  FAIL: $exe not built"; exit 1 }

$port = 18396
$cfg = Join-Path $work 'smoke.cfg'
(Get-Content (Join-Path $root 'mangband.cfg')) `
    -replace '^REPORT_TO_METASERVER\s*=.*', 'REPORT_TO_METASERVER = true' `
    -replace '^TCP_PORT\s*=.*', "TCP_PORT = $port" | Set-Content -Encoding ascii $cfg

$log = Join-Path $work 'smoke.log'
$err = Join-Path $work 'smoke.err'
$p = Start-Process -FilePath $exe -ArgumentList "-ctests/build/smoke.cfg" -WorkingDirectory $root `
    -RedirectStandardOutput $log -RedirectStandardError $err -PassThru -WindowStyle Hidden

$fails = 0
function Check($ok, $what) {
    if ($ok) { Write-Host "  ok   $what" }
    else { Write-Host "  FAIL $what"; $script:fails++ }
}

try {
    # Wait for start-up (up to 30 seconds)
    $text = ''
    for ($i = 0; $i -lt 60; $i++) {
        Start-Sleep -Milliseconds 500
        $text = ((Get-Content $log -Raw -ErrorAction SilentlyContinue) + (Get-Content $err -Raw -ErrorAction SilentlyContinue))
        if ($text -match 'Server is running version' -or $p.HasExited) { break }
    }
    Start-Sleep -Seconds 5   # Long enough for a metaserver report (every 4s)

    $text = ((Get-Content $log -Raw -ErrorAction SilentlyContinue) + (Get-Content $err -Raw -ErrorAction SilentlyContinue))
    Check (-not $p.HasExited) 'server is still running'
    Check ($text -notmatch 'OBSOLETE|obsolete|Error') 'data files load (no version errors)'
    Check ($text -match 'Server is running version 2100') 'protocol version is 2.1.0 (2100)'
    Check ($text -match 'REPORT_TO_METASERVER ignored') 'REPORT_TO_METASERVER = true is ignored, with a log line'
    Check ($text -notmatch 'Reporting to meta-server') 'never reports to the metaserver'

    $tcp = Get-NetTCPConnection -OwningProcess $p.Id -State Listen -ErrorAction SilentlyContinue
    Check (($tcp | Where-Object LocalPort -eq $port) -ne $null) "listens on its game port ($port)"
    $udp = Get-NetUDPEndpoint -OwningProcess $p.Id -ErrorAction SilentlyContinue
    Check ($udp -eq $null) 'opens no UDP socket (no metaserver sender)'

    # Logging in, and a client sending a bad command id (BUGS.md #17)
    . "$PSScriptRoot\mang-net.ps1"
    $nick = 'Smoketest'

    $c = Connect-Mang $port
    Send-MangLogin $c 0x2100 $nick 'smoke'
    Receive-Mang $c 1500
    Check (-not $c.Closed -and $c.Got.Count -gt 0) 'a 2.1.0 client can log in (the server answers and keeps the connection)'

    Send-Mang $c ([byte[]]@($PKT_COMMAND, 200))
    Receive-Mang $c 5000
    Check $c.Closed 'a bad command id (200) drops that connection'
    Check ((Text-Mang $c) -match 'Bad command id 200') 'the client is told why ("Bad command id 200.")'
    Close-Mang $c

    Start-Sleep -Milliseconds 500
    Check (-not $p.HasExited) 'the server survives the bad command id'

    # (If the server crashed, these can't connect: that's a failure, not an error)
    $ok = $false
    try {
        $c2 = Connect-Mang $port
        Send-MangLogin $c2 0x2100 $nick 'smoke'
        Receive-Mang $c2 1500
        $ok = (-not $c2.Closed -and $c2.Got.Count -gt 0)
        Close-Mang $c2
    } catch { }
    Check $ok 'the next client can still log in'

    $ok = $false
    try {
        $old = Connect-Mang $port
        Send-MangLogin $old 0x1403 $nick 'smoke'
        Receive-Mang $old 3000
        $ok = ($old.Closed -and (Text-Mang $old) -match 'Incompatible client version')
        Close-Mang $old
    } catch { }
    Check $ok 'a client older than 1.5.0 is turned away'
}
finally {
    if (-not $p.HasExited) { Stop-Process -Id $p.Id -Force }
}

if ($fails) { Write-Host "server-smoke: $fails check(s) FAILED"; exit 1 }
Write-Host 'server-smoke: all checks passed'
exit 0
