# Speaking the MAngband protocol from PowerShell, for smoke tests.
#
# Packets are a type byte followed by fields: %c/%uc = 1 byte,
# %d/%ud = 2 bytes, most significant first; %s = text ending in a 0 byte
# (see src/common/net-pack.c). Packet types are in src/common/pack.h.

$PKT_LOGIN = 1
$PKT_QUIT = 4
$PKT_COMMAND = 17
$CONNTYPE_PLAYER = 1

# A connection: the socket plus everything received on it so far
function Connect-Mang([int]$port) {
    $c = New-Object System.Net.Sockets.TcpClient
    $c.Connect('127.0.0.1', $port)
    $c.NoDelay = $true
    $s = $c.GetStream()
    $s.ReadTimeout = 200
    $conn = [pscustomobject]@{ Client = $c; Stream = $s; Got = (New-Object System.Collections.Generic.List[byte]); Closed = $false; HandshakeReply = 0 }

    # First the connection type (2 bytes; 1 = a player), which the server
    # answers before it takes a login (as the real client does it)
    Send-Mang $conn (U16 $CONNTYPE_PLAYER)
    Receive-Mang $conn 1000
    $conn.HandshakeReply = $conn.Got.Count
    $conn.Got.Clear()
    $conn
}

function Send-Mang($conn, [byte[]]$bytes) {
    $conn.Stream.Write($bytes, 0, $bytes.Length)
    $conn.Stream.Flush()
}

# Bytes for a 16-bit number and a text field
function U16([int]$v) { [byte[]]@((($v -shr 8) -band 0xFF), ($v -band 0xFF)) }
function Str([string]$t) { [byte[]]([System.Text.Encoding]::ASCII.GetBytes($t) + 0) }

# PKT_LOGIN: version, real name, host name, nick, password
function Send-MangLogin($conn, [int]$version, [string]$nick, [string]$pass) {
    $b = [byte[]]@($PKT_LOGIN) + (U16 $version) + (Str 'smoke') + (Str 'localhost') + (Str $nick) + (Str $pass)
    Send-Mang $conn $b
}

# Read for up to $ms milliseconds, or until the server closes the connection
function Receive-Mang($conn, [int]$ms) {
    $buf = New-Object byte[] 65536
    $until = (Get-Date).AddMilliseconds($ms)
    while ((Get-Date) -lt $until -and -not $conn.Closed) {
        try {
            $n = $conn.Stream.Read($buf, 0, $buf.Length)
            if ($n -le 0) { $conn.Closed = $true; break }
            for ($i = 0; $i -lt $n; $i++) { $conn.Got.Add($buf[$i]) }
        }
        catch [System.IO.IOException] {
            # Timeout: nothing yet. A reset means the server closed it.
            $inner = $_.Exception.InnerException
            if ($inner -is [System.Net.Sockets.SocketException] -and $inner.SocketErrorCode -ne 'TimedOut') {
                $conn.Closed = $true
            }
        }
    }
}

# Everything received, as text (for finding quit messages)
function Text-Mang($conn) {
    [System.Text.Encoding]::ASCII.GetString($conn.Got.ToArray())
}

function Close-Mang($conn) {
    try { $conn.Client.Close() } catch { }
}

$PKT_PLAY = 3
$PKT_BASIC_INFO = 7
$PKT_RESIZE = 16
$PKT_CHAR_INFO = 26
$PLAY_ROLL = 4
$PLAY_ENTER = 5
$PLAY_PLAY = 6

# 32-bit number, most significant byte first
function U32([long]$v) { [byte[]]@((($v -shr 24) -band 0xFF), (($v -shr 16) -band 0xFF), (($v -shr 8) -band 0xFF), ($v -band 0xFF)) }

# After logging in with a new name: make a character (human mage) and
# walk it into the game, as the real client does
function Enter-MangGame($conn) {
    $b = [byte[]]@($PKT_CHAR_INFO) + (U16 0) + (U16 1) + (U16 1)     # race, class, male
    foreach ($s in 0..5) { $b += (U16 $s) }                           # stat order
    Send-Mang $conn $b
    Send-Mang $conn ([byte[]]@($PKT_PLAY, $PLAY_ROLL))
    Receive-Mang $conn 1500
    Send-Mang $conn ([byte[]]@($PKT_RESIZE, 0) + (U16 24) + [byte[]]@(80))   # 80x24 main screen
    Send-Mang $conn ([byte[]]@($PKT_PLAY, $PLAY_ENTER))
    Receive-Mang $conn 1000
    Send-Mang $conn ([byte[]]@($PKT_PLAY, $PLAY_PLAY))
    Receive-Mang $conn 2000
}

# A character that already exists (loaded from its save): straight in
function Resume-MangGame($conn) {
    Send-Mang $conn ([byte[]]@($PKT_RESIZE, 0) + (U16 24) + [byte[]]@(80))
    Send-Mang $conn ([byte[]]@($PKT_PLAY, $PLAY_ENTER))
    Receive-Mang $conn 1000
    Send-Mang $conn ([byte[]]@($PKT_PLAY, $PLAY_PLAY))
    Receive-Mang $conn 2000
}

# Send a command (PKT_COMMAND, its id, its fields) and return what comes
# back in the next $ms milliseconds, as text
function Invoke-MangCommand($conn, [int]$id, [byte[]]$fields, [int]$ms = 2500) {
    $conn.Got.Clear()
    $b = [byte[]]@($PKT_COMMAND, $id)
    if ($fields) { $b += $fields }
    Send-Mang $conn $b
    Receive-Mang $conn $ms
    Text-Mang $conn
}

# Command ids by key and scheme, from the server's own table
# (tests\build\test_packet.exe --ids prints "id key scheme")
function Get-MangCommandIds([string]$exe) {
    # Case matters: 'H' and 'h' are different commands
    $ids = New-Object System.Collections.Hashtable ([StringComparer]::Ordinal)
    foreach ($line in (& $exe --ids)) {
        $f = $line -split ' '
        $key = "$([char][int]$f[1])/$($f[2])"
        if (-not $ids.ContainsKey($key)) { $ids[$key] = [int]$f[0] }
    }
    $ids
}

# A WebSocket connection: "GE" (from "GET") is its connection type
function Connect-MangWebSocket([int]$port) {
    $c = New-Object System.Net.Sockets.TcpClient
    $c.Connect('127.0.0.1', $port)
    $c.NoDelay = $true
    $s = $c.GetStream()
    $s.ReadTimeout = 200
    $conn = [pscustomobject]@{ Client = $c; Stream = $s; Got = (New-Object System.Collections.Generic.List[byte]); Closed = $false; HandshakeReply = 0 }
    Send-Mang $conn ([System.Text.Encoding]::ASCII.GetBytes('GE'))
    Start-Sleep -Milliseconds 300
    $req = "T / HTTP/1.1`r`nHost: localhost`r`nUpgrade: websocket`r`nConnection: Upgrade`r`n" +
           "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==`r`nSec-WebSocket-Version: 13`r`n`r`n"
    Send-Mang $conn ([System.Text.Encoding]::ASCII.GetBytes($req))
    Receive-Mang $conn 1500
    $conn
}

$PKT_MESSAGE = 46

# Send a chat line (also how test servers take "/test ..." commands, see
# src/server/test-hooks.c) and return what comes back in $ms milliseconds
function Invoke-MangChat($conn, [string]$text, [int]$ms = 1500) {
    $conn.Got.Clear()
    Send-Mang $conn ([byte[]]@($PKT_MESSAGE) + (Str $text))
    Receive-Mang $conn $ms
    Text-Mang $conn
}

# Just listen for $ms milliseconds; what came in, as text
function Wait-Mang($conn, [int]$ms) {
    $conn.Got.Clear()
    Receive-Mang $conn $ms
    Text-Mang $conn
}

# The readable lines in received text (messages are text between binary
# packet fields): runs of printable characters, at least 4 long
function Get-MangLines([string]$text) {
    [regex]::Matches($text, '[ -~]{4,}') | ForEach-Object { $_.Value }
}
