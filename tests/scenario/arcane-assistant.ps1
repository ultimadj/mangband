# Scenario: the arcane assistant on a real dungeon level (BUGS.md #45-#49).
#
# A new character buys an arcane assistant in town and goes to 250 ft
# (depth 5). There its assistant, with a full pack, is shown a long sword
# (and not shown a dagger). It should swap a pebble for the sword, read
# Identify on it before leaving, hand it over (nothing is worn, so it's
# better), go to town by Word of Recall paid from the pouch, never be
# ambushed on the way, and come back. With an empty pouch it should walk,
# and be ambushed.
#
# Trips take no time here (MULE_TIME_SCALE = 0), and ambushes are certain
# on foot (MULE_AMBUSH 100%, never fatal), so every check is deterministic.

. (Join-Path $PSScriptRoot 'harness.ps1')

$port = 18398   # Even: the next port is the admin console
$p = Start-ScenarioServer 'arcane' $port @(
    'MULE_TIME_SCALE = 0', 'MULE_AMBUSH = 100', 'MULE_AMBUSH_MAX = 100', 'MULE_DEATH = 0')
$ids = Get-Ids
$kBuy = "$([char]12)/4"     # Ctrl-L: buy or trade up
$kSend = "$([char]20)/0"    # Ctrl-T: send to town
$kLoot = '`/0'              # auto-loot on/off

try {
    Check (-not $p.HasExited) 'the test server starts with TEST_COMMANDS on'
    $c = New-ScenarioPlayer $port 'Arcanetest'
    $null = Test-Cmd $c 'gold 20000'
    $null = Test-Cmd $c 'invuln 30000'   # Monsters can't send it home

    # --- Buying it (in town) ---
    $r = Cmd $c $ids $kBuy (U32 5)
    Check ($r -match 'You buy an arcane assistant for 4000 gold') 'an arcane assistant costs 4,000 gold in town'
    $null = Cmd $c $ids 'X/4' (U32 1)            # Floor price 1: it sells anything
    $null = Test-Cmd $c 'strip'                   # Nothing worn: any gear is "better"
    $null = Test-Cmd $c 'mstock 5'                # 5 Identify scrolls to read
    $null = Test-Cmd $c 'pouch 1000'

    # --- Down to 250 ft ---
    $null = Test-Cmd $c 'depth 5'
    $null = Listen $c 3000
    $s = Get-MuleStatus $c
    Check ($s.depth -eq 5) 'the character is on dungeon level 5'
    Check ($s.kind -eq 5 -and $s.state -eq 0) 'the arcane assistant is with the character'

    # A full pack (1 slot of scrolls + 22 pebbles = 23), then a long sword
    # you've seen and a dagger you haven't
    $null = Test-Cmd $c 'fill 22 16 0'
    $sword = Test-Cmd $c 'item 23 17 -3 0'
    $dagger = Test-Cmd $c 'item 23 4 3 0 0'
    Check (($sword -join ' ') -match 'Long Sword') 'a long sword lies on the floor near the character'
    Check ((Get-MuleStatus $c).count -eq 23) 'the assistant''s pack is full'

    # --- Auto-loot on: collect, sort, set off, come back ---
    $r = Cmd $c $ids $kLoot $null 500
    Check ($r -match 'Auto-loot on') 'auto-loot turns on'
    $r = @($r) + (Listen $c 8000)
    $all = $r -join "`n"
    Check ($all -match 'drops a Rounded Pebble.* and picks up a Long Sword') 'full, it drops a pebble to pick up the sword it was shown'
    Check ($all -notmatch 'picks up a Dagger') 'it leaves the dagger you never saw'
    Check ($all -match 'reads Identify: .*Long Sword') 'it reads Identify on the sword before leaving'
    Check ($all -match 'hands you a Long Sword') 'it hands you the sword (better than wearing nothing)'
    Check ($all -match 'reads Word of Recall and vanishes') 'it leaves by Word of Recall'
    Check ($all -match 'is back with \d+ gold') 'it comes back from town'

    $ledger = (Test-Cmd $c 'ledger') -join "`n"
    $price = 0
    if ($ledger -match 'Went by Word of Recall: two scrolls for (\d+) gold') { $price = [int]$Matches[1] }
    Check ($price -gt 0) "the trip report says it paid for two Recall scrolls ($price gold)"
    Check ($ledger -notmatch 'Ambushed') 'never ambushed going by Recall (with ambushes certain on foot)'
    $s = Get-MuleStatus $c
    Check ($s.pouch -eq 1000 - $price) "the scrolls came out of the pouch (1000 -> $($s.pouch))"
    Check ($s.state -eq 0 -and $s.depth -eq 5) 'it is back with the character, still on level 5'
    Check (((Test-Cmd $c 'inven') -join ' ') -match 'Long Sword') 'the sword is in the character''s pack'
    $floor = (Test-Cmd $c 'floor') -join "`n"
    $daggerIdx = if (($dagger -join ' ') -match '^item (\d+) ') { $Matches[1] } else { 'none' }
    Check ($floor -match "floor $daggerIdx \d+ \d+ a Dagger \(1d4\) \(unseen\)") 'the unseen dagger is still on the floor'
    Check ($floor -match 'Rounded Pebble') 'the dropped pebble lies on the floor'

    # --- No money for scrolls: it walks, and is ambushed ---
    $null = Cmd $c $ids $kLoot $null 500          # Auto-loot off
    $null = Test-Cmd $c 'pouch 0'
    $null = Test-Cmd $c 'fill 3 16 0'
    $r = @(Cmd $c $ids $kSend $null 1000) + (Listen $c 4000)
    $all = $r -join "`n"
    Check ($all -match "can't afford Word of Recall") 'with an empty pouch it can''t afford Recall'
    Check ($all -match 'is back with') 'it walks there and back'
    $ledger = (Test-Cmd $c 'ledger') -join "`n"
    Check ($ledger -match 'Walked: the pouch couldn') 'the trip report says it walked'
    Check ($ledger -match 'Ambushed') 'on foot it was ambushed'
    Check (-not $p.HasExited) 'the server is still running'
    Close-Mang $c
}
catch {
    Write-Host "  FAIL scenario stopped: $_"
    $script:fails++
}
finally {
    Stop-ScenarioServer $p
}

# --- With trip times (a tenth of normal): Recall skips the road, not town ---
# Town takes 6 s; walking from level 5 would take 2 s each way (fast).
$p = Start-ScenarioServer 'arcane2' $port @('MULE_TIME_SCALE = 10', 'MULE_AMBUSH = 0')
try {
    $c = New-ScenarioPlayer $port 'Arcanetime'
    $null = Test-Cmd $c 'gold 20000'
    $null = Test-Cmd $c 'invuln 30000'   # Monsters can't send it home
    $null = Cmd $c $ids $kBuy (U32 5)
    $null = Cmd $c $ids 'X/4' (U32 1)
    $null = Test-Cmd $c 'pouch 1000'
    $null = Test-Cmd $c 'depth 5'
    $null = Listen $c 3000
    $null = Test-Cmd $c 'fill 2 16 0'
    $null = Cmd $c $ids $kSend $null 300
    $s = Get-MuleStatus $c
    # (The once-a-second tick may already have brought it to town, with all
    # 6 s there still to spend: that is the road taking no time too)
    Check ($s.recall -eq 1 -and ($s.timer -eq 0 -or ($s.state -eq 2 -and $s.timer -eq 6))) "by Recall the road takes no time (state $($s.state), $($s.timer) s, recall $($s.recall))"
    # The trip moves on with the server's once-a-second tick
    $null = Listen $c 1200
    $s = Get-MuleStatus $c
    Check ($s.state -eq 2 -and $s.timer -ge 3 -and $s.timer -le 6) "it is in town within a second, with its time there to spend ($($s.timer) s of 6)"
    $back = $false
    for ($i = 0; $i -lt 12 -and -not $back; $i++) {
        $back = ((Listen $c 1000) -join ' ') -match 'is back with'
    }
    Check $back 'it comes straight back when its time in town is up'
    $s = Get-MuleStatus $c
    Check ($s.state -eq 0 -and $s.recall -eq 0) 'back with you, the trip over'
    Close-Mang $c
}
catch {
    Write-Host "  FAIL timed scenario stopped: $_"
    $script:fails++
}
finally {
    Stop-ScenarioServer $p
}

$script:log | Set-Content -Encoding ascii (Join-Path $work 'arcane-scenario.log')
if ($script:fails) {
    Write-Host "arcane-assistant: $($script:fails) check(s) FAILED"
    Write-Host '  (what the server said; all of it is in testsbuildrcane-scenario.log:)'
    $script:log | Select-Object -Last 60 | ForEach-Object { Write-Host "    $_" }
    exit 1
}
Write-Host 'arcane-assistant: all checks passed'
