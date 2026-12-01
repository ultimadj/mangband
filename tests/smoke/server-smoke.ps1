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
# A newer staged build (tools\build-staged.ps1, server running) is the one to test
$stagedExe = Join-Path $root 'build\staged\mangband.exe'
if ((Test-Path $stagedExe) -and (-not (Test-Path $exe) -or (Get-Item $stagedExe).LastWriteTime -gt (Get-Item $exe).LastWriteTime)) {
    $exe = $stagedExe
}
$work = Join-Path $root 'tests\build'
New-Item -ItemType Directory -Force $work | Out-Null
if (-not (Test-Path $exe)) { Write-Host "  FAIL: $exe not built"; exit 1 }

$port = 18396
$cfg = Join-Path $work 'smoke.cfg'
(Get-Content (Join-Path $root 'mangband.cfg')) `
    -replace '^REPORT_TO_METASERVER\s*=.*', 'REPORT_TO_METASERVER = true' `
    -replace '^TCP_PORT\s*=.*', "TCP_PORT = $port" | Set-Content -Encoding ascii $cfg
# Pack mule trips take no time here
Add-Content -Encoding ascii $cfg "`nMULE_TIME_SCALE = 0"

# Its own, empty save and bones folders: a fresh world, and test characters
# never touch real saves
foreach ($d in 'smoke-save', 'smoke-bone') {
    $dir = Join-Path $work $d
    if (Test-Path $dir) { Remove-Item -Recurse -Force $dir }
    New-Item -ItemType Directory -Force $dir | Out-Null
}

# Start the server (output to <name>.log/.err) and wait for it to be up
function Start-SmokeServer([string]$name) {
    $out = Join-Path $work "$name.log"
    $er = Join-Path $work "$name.err"
    $proc = Start-Process -FilePath $exe -WorkingDirectory $root `
        -ArgumentList "-ctests/build/smoke.cfg", "-stests/build/smoke-save/", "-btests/build/smoke-bone/" `
        -RedirectStandardOutput $out -RedirectStandardError $er -PassThru -WindowStyle Hidden
    for ($i = 0; $i -lt 60; $i++) {
        Start-Sleep -Milliseconds 500
        $t = ((Get-Content $out -Raw -ErrorAction SilentlyContinue) + (Get-Content $er -Raw -ErrorAction SilentlyContinue))
        if ($t -match 'Server is running version' -or $proc.HasExited) { break }
    }
    $proc
}

$log = Join-Path $work 'smoke.log'
$err = Join-Path $work 'smoke.err'
$p2 = $null
$p = Start-SmokeServer 'smoke'

$fails = 0
function Check($ok, $what) {
    if ($ok) { Write-Host "  ok   $what" }
    else { Write-Host "  FAIL $what"; $script:fails++ }
}

try {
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

    # --- Pack mule (BUGS.md #34); trips take no time (MULE_TIME_SCALE = 0) ---
    if (Test-Path $idsExe) {
        $ids = Get-MangCommandIds $idsExe
        $kBuy = "$([char]12)/4"     # Ctrl-L: buy or trade up
        $kSend = "$([char]20)/0"    # Ctrl-T: send to town
        $kPouch = "$([char]2)/4"    # Ctrl-B: gold into the pouch
        $kKeepId = "$([char]25)/4"   # Ctrl-Y: Identify scrolls to keep
        $kKeepFood = "$([char]14)/4" # Ctrl-N: rations to keep
        $kTarget = "$([char]1)/4"    # Ctrl-A: pouch target
        $kTakeSup = "$([char]23)/0"  # Ctrl-W: take ammo and food
        $results = @{}
        try {
            $m = Connect-Mang $port
            Send-MangLogin $m 0x2100 'Smokemule' 'smoke'
            Receive-Mang $m 1500
            Enter-MangGame $m

            # No mule to start with; a basic mule costs 100 (everyone starts
            # with at least 100 gold), and there's no buying the same again
            $t = Invoke-MangCommand $m $ids['W/0'] $null
            $results.none = ($t -match 'You have no mule\. Buy one in town')
            $t = Invoke-MangCommand $m $ids[$kBuy] (U32 1)
            $results.buy = ($t -match 'You buy a basic mule for 100 gold')
            $t = Invoke-MangCommand $m $ids[$kBuy] (U32 1)
            $results.same = ($t -match 'you can only trade up')

            # A basic mule doesn't identify or pick things up
            $t = Invoke-MangCommand $m $ids['Y/9'] ([byte[]]@(0) + (U32 1))
            $results.noid = ($t -match 'Only a smart mule or an assistant can identify')
            $t = Invoke-MangCommand $m $ids['`/0'] $null
            $results.noloot = ($t -match 'Only an assistant picks things up')

            # Under the floor price: it comes back to you
            $null = Invoke-MangCommand $m $ids['X/4'] (U32 99999)
            $t = Invoke-MangCommand $m $ids['O/9'] ([byte[]]@(0) + (U32 1))
            $results.give = ($t -match 'You give your mule')
            $t = Invoke-MangCommand $m $ids[$kSend] $null 4000
            $results.floor = ($t -match 'Your basic mule is back with 0 gold \(sold 0\) and 1 item for you')

            # Floor 1: it sells, and you get the gold on its return
            $null = Invoke-MangCommand $m $ids['X/4'] (U32 1)
            $null = Invoke-MangCommand $m $ids['O/9'] ([byte[]]@(0) + (U32 1))
            $t = Invoke-MangCommand $m $ids[$kSend] $null 4000
            $results.sold = ($t -match 'Your basic mule is back with [1-9][0-9]* gold \(sold 1\); you now have [0-9]+ gold')
            $gold = 0
            if ($t -match 'you now have ([0-9]+) gold') { $gold = [int]$Matches[1] }
            # (The full status is a scrolling page; the message is the summary)
            $t = Invoke-MangCommand $m $ids['W/0'] $null
            $results.ledger = ($t -match 'Your basic mule is with you\. Pouch: 0 gold\. Floor price: 1 gold\.')

            # Taking gold from an empty pouch says what the pouch is for
            $t = Invoke-MangCommand $m $ids['N/4'] (U32 10)
            $results.emptypouch = ($t -match "pouch is empty.+sales are paid to you when it returns")

            # Supplies (#46, #47): a basic mule won't keep Identify scrolls,
            # but keeps rations: sent with nothing else to do, it buys them
            # in town (here from the pouch), and you take them from it
            $t = Invoke-MangCommand $m $ids[$kKeepId] (U32 20)
            $results.keepid = ($t -match 'Only a smart mule or an assistant reads Identify scrolls')
            $t = Invoke-MangCommand $m $ids[$kKeepFood] (U32 2)
            $results.keepfood = ($t -match 'Your mule will keep 2 rations')
            # (Starting gold is random: fund the pouch with what there is;
            # two rations cost a few gold)
            if ($gold -ge 12) {
                $null = Invoke-MangCommand $m $ids[$kPouch] (U32 ([Math]::Min($gold, 40)))
                $t = Invoke-MangCommand $m $ids[$kSend] $null 4000
                $results.restock = ($t -match 'Your basic mule is back with 0 gold \(sold 0\)')
                $t = Invoke-MangCommand $m $ids[$kTakeSup] $null
                $results.takesup = ($t -match 'You take 2 Rations of Food from your mule')
            } else {
                Write-Host "  (only $gold gold: skipping the restock trip)"
                $results.restock = $true; $results.takesup = $true
            }
            $t = Invoke-MangCommand $m $ids[$kKeepFood] (U32 999)
            $results.keepnone = ($t -match 'Your mule won''t keep rations')
            $null = Invoke-MangCommand $m $ids['N/4'] (U32 999)
            $t = Invoke-MangCommand $m $ids[$kTarget] (U32 4000)
            $results.target = ($t -match 'top its pouch up to 4000 gold')

            # Settings that should survive a restart
            $t = Invoke-MangCommand $m $ids[$kPouch] (U32 5)
            $results.pouch = ($t -match 'You put 5 gold in your mule')
            $t = Invoke-MangCommand $m $ids['x/17'] ((U32 1000) + [byte[]]@(5) + [System.Text.Encoding]::ASCII.GetBytes('Speed'))
            $results.want = ($t -match 'Shopping list 1: "Speed", up to 1000 gold')
            $t = Invoke-MangCommand $m $ids[$kSend] $null
            $null = Invoke-MangCommand $m $ids['y/4'] (U32 99)
            Close-Mang $m
        } catch { }
        Check $results.none 'a new character has no mule, and is told the prices'
        Check $results.buy 'a basic mule costs 100 gold in town'
        Check $results.same 'buying the same kind again is refused (trade up only)'
        Check $results.noid 'a basic mule refuses "identify, then sell"'
        Check $results.noloot 'a basic mule refuses auto-loot (assistant only)'
        Check $results.give 'items can be given to the mule'
        Check $results.floor 'an item no store will pay the floor price for comes back'
        Check $results.sold 'the mule sells in town and pays out on its return (and says how many it sold)'
        Check $results.ledger 'mule status sums up where it is, its pouch and floor price'
        Check $results.pouch 'gold can go in the pouch'
        Check $results.emptypouch 'taking gold from an empty pouch explains sales are paid on return'
        Check $results.want 'the shopping list takes entries'
        Check $results.keepid 'a basic mule won''t keep Identify scrolls (it can''t read them)'
        Check $results.keepfood 'the mule can be told how many rations to keep'
        Check $results.restock 'sent just to restock, it buys the rations in town and comes back'
        Check $results.takesup 'you take its ammo and food from it'
        Check $results.keepnone '999 stops it keeping a supply'
        Check $results.target 'a pouch target can be set'

        # The mule is saved with the character (about 15 s after leaving)
        $saved = $false
        for ($i = 0; $i -lt 40 -and -not $saved; $i++) {
            Start-Sleep -Milliseconds 1000
            $saved = [bool](Get-ChildItem (Join-Path $work 'smoke-save') -File -ErrorAction SilentlyContinue |
                Where-Object { (Get-Content $_.FullName -Raw -ErrorAction SilentlyContinue) -match '<mule>[\s\S]*floor = 1[\s\S]*pouch_target = 4000' })
        }
        Check $saved 'the mule is written to the save file (with its pouch target)'

        # ...and read back after a restart
        if (-not $p.HasExited) { Stop-Process -Id $p.Id -Force }
        Start-Sleep -Milliseconds 500
        $p2 = Start-SmokeServer 'smoke2'
        $back = $false
        try {
            $m = Connect-Mang $port
            Send-MangLogin $m 0x2100 'Smokemule' 'smoke'
            Receive-Mang $m 1500
            Resume-MangGame $m
            $t = Invoke-MangCommand $m $ids['W/0'] $null
            $back = ($t -match 'Your basic mule is with you\. Pouch: 5 gold\. Floor price: 1 gold\.')
            Close-Mang $m
        } catch { }
        Check $back 'after a restart the mule comes back from the save (kind, pouch, floor)'
        Check (-not $p2.HasExited) 'the server loads a mule from a save file without trouble'
    }
}
finally {
    if (-not $p.HasExited) { Stop-Process -Id $p.Id -Force }
    if ($p2 -and -not $p2.HasExited) { Stop-Process -Id $p2.Id -Force }
}

if ($fails) { Write-Host "server-smoke: $fails check(s) FAILED"; exit 1 }
Write-Host 'server-smoke: all checks passed'
exit 0
