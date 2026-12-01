# Started (hidden) by build-staged.ps1: wait until nothing runs $Target,
# then copy $Staged (and its .pdb) over it. Logs to build\staged\swap.log.
param([string]$Staged, [string]$Target, [string]$Lock)

$log = Join-Path (Split-Path -Parent $Staged) 'swap.log'
function Log($m) { Add-Content -Path $log -Value ("{0}  {1}" -f (Get-Date -Format 'yyyy-MM-dd HH:mm:ss'), $m) }

Log "waiting for $Target to exit"
while (Get-Process -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $Target }) {
    Start-Sleep -Milliseconds 500
}

# The file can stay locked for a moment after the process ends
$done = $false
for ($i = 0; $i -lt 60 -and -not $done; $i++) {
    try {
        Copy-Item $Staged $Target -Force -ErrorAction Stop
        $pdb = [IO.Path]::ChangeExtension($Staged, 'pdb')
        if (Test-Path $pdb) { Copy-Item $pdb ([IO.Path]::ChangeExtension($Target, 'pdb')) -Force -ErrorAction SilentlyContinue }
        $done = $true
    }
    catch { Start-Sleep -Milliseconds 500 }
}
if ($done) { Log "installed $Target" } else { Log "FAILED to install $Target (still locked)" }
if ($Lock) { Remove-Item $Lock -Force -ErrorAction SilentlyContinue }
