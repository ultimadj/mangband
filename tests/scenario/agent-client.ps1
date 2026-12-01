# Scenario: the Windows client's agent bridge (MCP) and autopilot modes
# (BUGS.md #53, docs/agent-api.md).
#
# Starts a test server and the real mangclient.exe, from a copy in
# tests\build\agentclient with its own INI (USERPROFILE points there too, so
# the player's own mangclient.ini and login are never used), logged in as a
# test character with --agent. Then, over MCP on 127.0.0.1, it reads the
# game, sends keys, sets up the level with /test chat typed into the client,
# and runs the explore and collect modes on dungeon level 1. It also checks
# the bridge is off without --agent, refuses web pages (Origin), and isn't
# reachable from the network.

. (Join-Path $PSScriptRoot 'harness.ps1')

$port = 18406
$mcpPort = 18452
$clientExe = Join-Path $root 'mangclient.exe'
$stagedClient = Join-Path $root 'build\staged\mangclient.exe'
if ((Test-Path $stagedClient) -and (Get-Item $stagedClient).LastWriteTime -gt (Get-Item $clientExe).LastWriteTime) { $clientExe = $stagedClient }

# The client's own folder and INI
$cdir = Join-Path $work 'agentclient'
if (Test-Path $cdir) { Remove-Item -Recurse -Force $cdir }
New-Item -ItemType Directory -Force $cdir | Out-Null
Copy-Item $clientExe (Join-Path $cdir 'mangclient.exe')
$ini = @"
[MAngband]
nick=Agenttest
pass=test
host=127.0.0.1
port=$port

[Windows32]
LibPath=$root\lib\

[Agent]
port=$mcpPort
"@
Set-Content -Encoding ascii (Join-Path $cdir 'mangclient.ini') $ini

function Start-TestClient([string[]]$extra) {
    $old = $env:USERPROFILE
    $env:USERPROFILE = $cdir
    try {
        $a = @{ FilePath = (Join-Path $cdir 'mangclient.exe'); WorkingDirectory = $cdir; PassThru = $true; WindowStyle = 'Minimized' }
        if ($extra) { $a.ArgumentList = $extra }
        Start-Process @a
    } finally { $env:USERPROFILE = $old }
}

$script:rpcId = 0
function Invoke-Mcp([string]$method, $params, [hashtable]$headers = @{}) {
    $script:rpcId++
    $body = @{ jsonrpc = '2.0'; id = $script:rpcId; method = $method }
    if ($params) { $body.params = $params }
    $json = $body | ConvertTo-Json -Depth 10 -Compress
    Invoke-RestMethod -Uri "http://127.0.0.1:$mcpPort/mcp" -Method Post -Body $json `
        -ContentType 'application/json' -Headers $headers -TimeoutSec 10
}
function Tool([string]$name, $arguments = @{}) {
    $r = Invoke-Mcp 'tools/call' @{ name = $name; arguments = $arguments }
    $t = $r.result.content[0].text
    if ($t -match '^\s*[\{\[]') { try { return ($t | ConvertFrom-Json) } catch { } }
    $t
}
function Port-Open([string]$ip, [int]$p) {
    $t = New-Object System.Net.Sockets.TcpClient
    try { $iar = $t.BeginConnect($ip, $p, $null, $null); $ok = $iar.AsyncWaitHandle.WaitOne(1000) -and $t.Connected; $ok }
    catch { $false } finally { $t.Close() }
}

$p = Start-ScenarioServer 'agent' $port @('MULE_TIME_SCALE = 0')
$client = $null
try {
    # A character for the client to play (made over the protocol, saved)
    $c = New-ScenarioPlayer $port 'Agenttest'
    $null = Test-Cmd $c 'invuln 30000'
    Close-Mang $c
    # The server saves a character some seconds after it leaves
    $saved = $false
    for ($i = 0; $i -lt 60 -and -not $saved; $i++) {
        Start-Sleep -Milliseconds 500
        $saved = Test-Path (Join-Path $work 'agent-save/Agenttest')
    }
    Check $saved 'the test character is saved for the client to log in'

    # --- Off unless asked for ---
    $client = Start-TestClient @('--autologin')
    Start-Sleep -Seconds 8
    Check (-not (Port-Open '127.0.0.1' $mcpPort)) 'without --agent the client opens no MCP port'
    Stop-Process -Id $client.Id -Force; Start-Sleep -Seconds 4

    # --- With --agent ---
    $client = Start-TestClient @('--agent', '--autologin')
    $up = $false
    for ($i = 0; $i -lt 40 -and -not $up; $i++) { Start-Sleep -Milliseconds 500; $up = Port-Open '127.0.0.1' $mcpPort }
    Check $up "with --agent the client listens on 127.0.0.1:$mcpPort"

    $init = Invoke-Mcp 'initialize' @{ protocolVersion = '2025-03-26'; capabilities = @{}; clientInfo = @{ name = 'test'; version = '1' } }
    Check ($init.result.serverInfo.name -eq 'mangband-client' -and $init.result.capabilities.tools) 'MCP initialize answers with the server info and tools capability'
    $tools = (Invoke-Mcp 'tools/list' $null).result.tools.name
    Check ((@('get_state', 'get_screen', 'get_map', 'send_keys', 'chat', 'set_mode', 'list_modes') | Where-Object { $tools -notcontains $_ }).Count -eq 0) "tools/list has the contract's tools ($($tools.Count))"

    # Wait until the character is in the game
    $st = $null
    for ($i = 0; $i -lt 60; $i++) { $st = Tool 'get_state'; if ($st.name -eq 'Agenttest' -and $st.mhp -gt 0) { break }; Start-Sleep -Milliseconds 500 }
    Check ($st.name -eq 'Agenttest' -and $st.mhp -gt 0) "get_state reads the character (level $($st.level), HP $($st.hp)/$($st.mhp), $($st.class))"
    # (The welcome text stays up until the client first redraws: give it a moment)
    for ($i = 0; $i -lt 20; $i++) { $screen = Tool 'get_screen'; if ($screen -match '@') { break }; Start-Sleep -Milliseconds 500 }
    if ($screen -notmatch '@') {
        Write-Host ("    (mode: " + ((Tool 'get_mode') | ConvertTo-Json -Compress) + ")") Write-Host '    (client screen:)'; ($screen -split "`n") | Where-Object { $_.Trim() } | ForEach-Object { Write-Host "    | $_" } }
    Check (($screen -split "`n").Count -ge 24 -and $screen -match '@') 'get_screen returns the screen with the character on it'

    # Security
    $refused = $false
    try { Invoke-Mcp 'ping' $null @{ Origin = 'http://evil.example' } | Out-Null } catch { $refused = ($_.Exception.Response.StatusCode.value__ -eq 403) }
    Check $refused 'a request from a web page (foreign Origin) is refused (403)'
    $lan = (Get-NetIPAddress -AddressFamily IPv4 -ErrorAction SilentlyContinue | Where-Object { $_.IPAddress -notlike '127.*' -and $_.IPAddress -notlike '169.254.*' } | Select-Object -First 1).IPAddress
    if ($lan) { Check (-not (Port-Open $lan $mcpPort)) "not reachable from the network ($lan)" }

    # --- To level 1, with an item to collect, by typing /test into the client ---
    $null = Tool 'chat' @{ text = '/test depth 1' }
    $deep = $false
    for ($i = 0; $i -lt 20 -and -not $deep; $i++) { Start-Sleep -Milliseconds 500; $deep = ((Tool 'get_state').depth -eq 1) }
    Check $deep 'chat sends a line to the server (a /test recall took it to level 1)'
    Start-Sleep -Seconds 1
    $map0 = Tool 'get_map' @{ radius = 6 }
    Check ($map0 -match '@') 'get_map shows the character on the map'
    $pos0 = if ($map0 -match 'map position (\d+),(\d+)') { "$($Matches[1]),$($Matches[2])" } else { '' }

    # A walk step by keys
    $null = Tool 'send_keys' @{ keys = ';6' }; $null = Tool 'send_keys' @{ keys = ';4' }
    Start-Sleep -Milliseconds 800

    # --- collect: an item two steps away ---
    $null = Tool 'chat' @{ text = '/test item 23 17 1 0' }
    Start-Sleep -Milliseconds 800
    $modes = (Tool 'list_modes').modes.name
    Check ((@('idle', 'rest', 'explore', 'collect', 'hunt', 'descend', 'flee') | Where-Object { $modes -notcontains $_ }).Count -eq 0) "list_modes has the contract's modes"
    $r = Tool 'set_mode' @{ mode = 'collect' }
    Check ($r.mode -eq 'collect') 'set_mode switches to collect'
    $got = $false
    for ($i = 0; $i -lt 20 -and -not $got; $i++) {
        Start-Sleep -Milliseconds 500
        $got = (((Tool 'get_inventory').items.name) -join ' ') -match 'Long Sword'
    }
    Check $got 'collect walks to the long sword and picks it up'
    # It goes on to any other items in view, and stops (saying why) when
    # there are none; set_mode idle stops it at once
    $m = Tool 'get_mode'
    Write-Host "    (collect now: $($m.mode) $($m.detail))"
    $null = Tool 'set_mode' @{ mode = 'idle' }
    Check ((Tool 'get_mode').mode -eq 'idle') 'set_mode idle stops the autopilot'

    # --- explore: it walks the level by itself until something stops it ---
    $null = Tool 'set_mode' @{ mode = 'explore' }
    $positions = @{}
    $stopped = $null
    for ($i = 0; $i -lt 40; $i++) {
        Start-Sleep -Milliseconds 500
        $mp = Tool 'get_map' @{ radius = 1 }
        if ($mp -match 'map position (\d+),(\d+)') { $positions["$($Matches[1]),$($Matches[2])"] = 1 }
        $m = Tool 'get_mode'
        if ($m.mode -ne 'explore') { $stopped = $m; break }
    }
    # (A real level: a monster may be in view at once, and explore rightly
    # stops and says so instead of walking)
    $why = if ($stopped) { $stopped.detail } else { '' }
    Check ($positions.Count -ge 5 -or $why -match '^(monster .+ in view|explored all)') "explore moves the character around the level, or stops and says why ($($positions.Count) places in 20 s)"
    if ($stopped) { Write-Host "    (explore stopped: $($stopped.detail))" } else { Write-Host '    (explore still running after 20 s)' }
    $null = Tool 'set_mode' @{ mode = 'idle' }
    $msgs = (Tool 'get_messages' @{ count = 30 }).messages -join ' | '
    Check ($msgs -match '\[Agent\] explore') 'mode changes show in the game messages'
    Check (-not $p.HasExited) 'the server is still running'
}
catch {
    Write-Host "  FAIL scenario stopped: $_ $($_.InvocationInfo.PositionMessage)"
    $script:fails++
}
finally {
    if ($client -and -not $client.HasExited) { Stop-Process -Id $client.Id -Force }
    Stop-ScenarioServer $p
}

if ($script:fails) { Write-Host "agent-client: $($script:fails) check(s) FAILED"; exit 1 }
Write-Host 'agent-client: all checks passed'
