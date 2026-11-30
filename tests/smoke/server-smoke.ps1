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

# Its own, empty save and bones folders: a fresh world, and test characters
# never touch real saves
foreach ($d in 'smoke-save', 'smoke-bone') {
    $dir = Join-Path $work $d
    if (Test-Path $dir) { Remove-Item -Recurse -Force $dir }
    New-Item -ItemType Directory -Force $dir | Out-Null
}

$log = Join-Path $work 'smoke.log'
$err = Join-Path $work 'smoke.err'
$p = Start-Process -FilePath $exe -WorkingDirectory $root `
    -ArgumentList "-ctests/build/smoke.cfg", "-stests/build/smoke-save/", "-btests/build/smoke-bone/" `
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

    # --- Security review fixes (BUGS.md #18-#25) ---

    # #3: an info request of an unknown kind drops the client
    $ok = $false; $why = ''
    try {
        $c = Connect-Mang $port
        Send-MangLogin $c 0x2100 'Smokeinfo' 'smoke'
        Receive-Mang $c 1000
        Send-Mang $c ([byte[]]@($PKT_BASIC_INFO, 15) + (U16 0))
        Receive-Mang $c 4000
        $ok = $c.Closed; $why = (Text-Mang $c)
        Close-Mang $c
    } catch { }
    Check ($ok -and $why -match 'Bad info request 15') 'an unknown info request (15) drops that client, with a reason'
    Check (-not $p.HasExited) 'the server survives the bad info request'

    # #4: someone else can't take over a character that's logged in
    $ok1 = $ok2 = $ok3 = $false
    try {
        $owner = Connect-Mang $port
        Send-MangLogin $owner 0x2100 'Smokeowner' 'right'
        Receive-Mang $owner 1000
        $thief = Connect-Mang $port
        Send-MangLogin $thief 0x2100 'Smokeowner' 'wrong'
        Receive-Mang $thief 3000
        Receive-Mang $owner 500
        $ok1 = ($thief.Closed -and (Text-Mang $thief) -match 'Incorrect password')
        $ok2 = (-not $owner.Closed)
        Close-Mang $thief

        # The owner can still come back from somewhere else
        $again = Connect-Mang $port
        Send-MangLogin $again 0x2100 'Smokeowner' 'right'
        Receive-Mang $again 1500
        Receive-Mang $owner 1500
        $ok3 = ((-not $again.Closed) -and $owner.Closed)
        Close-Mang $again; Close-Mang $owner
    } catch { }
    Check $ok1 'logging in to a character in use with the wrong password is refused'
    Check $ok2 '...and the player using it stays connected'
    Check $ok3 'the right password still takes the character over (reconnect)'

    # #5: a WebSocket frame claiming a huge length is refused
    $ok = $false; $hs = $false
    try {
        $ws = Connect-MangWebSocket $port
        $hs = ((Text-Mang $ws) -match '101 Switching Protocols')
        # FIN+binary, masked, 64-bit length 2^32 (high half non-zero), mask key
        Send-Mang $ws ([byte[]]@(0x82, 0xFF, 0, 0, 0, 1, 0, 0, 0, 0, 1, 2, 3, 4))
        Receive-Mang $ws 3000
        $ok = $ws.Closed
        Close-Mang $ws
    } catch { }
    Check $hs 'a WebSocket client gets the upgrade'
    Check $ok 'a WebSocket frame claiming 4 GB is refused (connection dropped)'
    Check (-not $p.HasExited) 'the server survives the WebSocket frame'

    # In the game: help (#8), a spell not in the book (#6), an 80-letter
    # inscription (#1) and an item number past the pack (#2)
    $idsExe = Join-Path $work 'test_packet.exe'
    if (-not (Test-Path $idsExe)) {
        Check $false 'in-game checks need tests\build\test_packet.exe (run the unit tests first)'
    }
    else {
        $ids = Get-MangCommandIds $idsExe
        $in = $help = $spell = $long = $bad = $why = $false
        try {
            $g = Connect-Mang $port
            Send-MangLogin $g 0x2100 'Smokeplay' 'smoke'
            Receive-Mang $g 1500
            Enter-MangGame $g
            $in = (-not $g.Closed)

            Send-Mang $g ([byte[]]@($PKT_COMMAND, $ids['?/29'], 0x20))
            Receive-Mang $g 1500
            $help = (-not $g.Closed)

            Send-Mang $g ([byte[]]@($PKT_COMMAND, $ids['m/22'], 0, 0xF1, 200))   # book 0, auto-aim, spell 200
            Receive-Mang $g 1500
            $spell = (-not $g.Closed)

            $text = [byte[]]@(1..80 | ForEach-Object { 0x41 })
            Send-Mang $g ([byte[]]@($PKT_COMMAND, $ids['{/11'], 0, 80) + $text)
            Receive-Mang $g 1500
            $long = (-not $g.Closed)

            Send-Mang $g ([byte[]]@($PKT_COMMAND, $ids['d/9'], 127) + (U32 1))
            Receive-Mang $g 5000
            $bad = $g.Closed; $why = (Text-Mang $g)
            Close-Mang $g
        } catch { }
        Check $in 'a new character can be made and enter the game'
        Check $help 'the help command works (its scheme is in the table)'
        Check $spell 'casting a spell number not in the book is ignored'
        Check $long 'an 80-letter inscription is accepted (no overflow)'
        Check ($bad -and $why -match 'Bad item 127') 'dropping item 127 (past the pack) drops that client, with a reason'
        Start-Sleep -Milliseconds 500
        Check (-not $p.HasExited) 'the server survives all of it'
    }
}
finally {
    if (-not $p.HasExited) { Stop-Process -Id $p.Id -Force }
}

if ($fails) { Write-Host "server-smoke: $fails check(s) FAILED"; exit 1 }
Write-Host 'server-smoke: all checks passed'
exit 0
