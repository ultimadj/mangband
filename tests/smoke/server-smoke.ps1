# Server smoke test: start the real mangband.exe for a few seconds and check
# that it
#   - starts with the 2.1.0 data files (lib/edit "V:" lines match),
#   - reports protocol version 2.1.0 (0x2100),
#   - never registers with the public server list, even when the config
#     file asks it to (REPORT_TO_METASERVER = true), and opens no UDP socket.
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
}
finally {
    if (-not $p.HasExited) { Stop-Process -Id $p.Id -Force }
}

if ($fails) { Write-Host "server-smoke: $fails check(s) FAILED"; exit 1 }
Write-Host 'server-smoke: all checks passed'
exit 0
