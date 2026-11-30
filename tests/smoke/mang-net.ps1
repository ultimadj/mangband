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
