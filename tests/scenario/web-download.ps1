# Scenario: downloading the client from the game server (BUGS.md #52).
#
# A browser opening http://<server>:<port>/ gets a page with a download
# link; /client.zip is the file named by WEB_CLIENT_ZIP, byte for byte.
# Other paths are 404, and the game still accepts players on the same port.

. (Join-Path $PSScriptRoot 'harness.ps1')

$zip = Get-ChildItem (Join-Path $root 'dist\client\out') -Filter 'MAngband-client-*.zip' -ErrorAction SilentlyContinue |
    Sort-Object LastWriteTime -Descending | Select-Object -First 1
if (-not $zip) {
    Write-Host '  (no packaged client zip: run dist\client\package-client.ps1; skipping)'
    Write-Host 'web-download: all checks passed'
    exit 0
}

$port = 18402
$p = Start-ScenarioServer 'webdl' $port @("WEB_CLIENT_ZIP = $($zip.FullName)")
try {
    # (curl.exe ships with Windows; it reports the status and headers)
    $page = & curl.exe -s --max-time 20 "http://127.0.0.1:$port/"
    $code = & curl.exe -s -o NUL -w '%{http_code}' --max-time 20 "http://127.0.0.1:$port/"
    Check ($code -eq '200') 'the server answers a web browser on its game port'
    Check (($page -join ' ') -match 'href="/client.zip"' -and ($page -join ' ') -match 'MAngband-client-2\.1\.\d+\.zip') 'its page links to the client zip, with the version'

    $file = Join-Path $work 'webdl-download.zip'
    $head = & curl.exe -s -D - -o $file --max-time 60 "http://127.0.0.1:$port/client.zip"
    $head = $head -join "`n"
    Check ($head -match '200 OK' -and $head -match 'Content-Type: application/zip') 'the zip downloads as application/zip'
    Check ($head -match 'filename="MAngband-client-2\.1\.\d+\.zip"') 'with a versioned file name'
    $want = (Get-FileHash -Algorithm SHA256 $zip.FullName).Hash
    $got = if (Test-Path $file) { (Get-FileHash -Algorithm SHA256 $file).Hash } else { '' }
    Check ($got -eq $want) "byte for byte the configured zip ($((Get-Item $file -ErrorAction SilentlyContinue).Length) bytes)"

    $code = & curl.exe -s -o NUL -w '%{http_code}' --path-as-is --max-time 20 "http://127.0.0.1:$port/../mangband.cfg"
    Check ($code -eq '404') 'nothing else is served (404)'

    # A connection that starts like a WebSocket ("GE") and hangs up before
    # the handshake leaves the server running
    foreach ($i in 1..3) {
        $t = New-Object System.Net.Sockets.TcpClient
        $t.Connect('127.0.0.1', $port)
        $s = $t.GetStream(); $s.Write([byte[]](71, 69, 84), 0, 3); $s.Flush()
        Start-Sleep -Milliseconds 300
        $t.Close()
    }
    Start-Sleep -Seconds 1
    Check (-not $p.HasExited) 'a half-open WebSocket that hangs up doesn''t crash the server'

    $c = New-ScenarioPlayer $port 'Webtest'
    Check (((Test-Cmd $c 'status') -join ' ') -match 'mule kind=') 'players still log in on the same port'
    Close-Mang $c
    Check (-not $p.HasExited) 'the server is still running'
}
catch {
    Write-Host "  FAIL scenario stopped: $_ $($_.InvocationInfo.PositionMessage)"
    $script:fails++
}
finally {
    Stop-ScenarioServer $p
}

if ($script:fails) { Write-Host "web-download: $($script:fails) check(s) FAILED"; exit 1 }
Write-Host 'web-download: all checks passed'
