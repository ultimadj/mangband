# Build and run the MAngband tests.
#
#   powershell -ExecutionPolicy Bypass -File tests\run-tests.ps1           # everything
#   powershell -ExecutionPolicy Bypass -File tests\run-tests.ps1 -NoSmoke  # unit tests only
#
# Unit tests are compiled with the Visual Studio C compiler (found with
# vswhere). The smoke test starts the real mangband.exe, so build it first.
param([switch]$NoSmoke)

$ErrorActionPreference = 'Stop'
$tests = $PSScriptRoot
$root = Split-Path -Parent $tests
$out = Join-Path $tests 'build'
New-Item -ItemType Directory -Force $out | Out-Null

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -property installationPath
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars32.bat'
if (-not (Test-Path $vcvars)) { throw "Visual Studio C tools not found ($vcvars)" }

# Same defines as the Windows client build
$defines = '/DWINDOWS /DWIN32 /DUSE_WIN /D_MFC_VER /DSTDVA /D_CRT_SECURE_NO_DEPRECATE /D_CRT_SECURE_NO_WARNINGS'
$common = "$root\src\common"

$suites = [ordered]@{
    'test_version' = @("$tests\unit\test_version.c")
    'test_packet'  = @("$tests\unit\test_packet.c", "$root\src\server\tables.c", "$common\md5.c", "$common\z-util.c", "$common\z-form.c", "$common\z-virt.c")
    'test_mule'    = @("$tests\unit\test_mule.c", "$common\z-util.c", "$common\z-form.c", "$common\z-virt.c")
    'test_pad'     = @("$tests\unit\test_pad.c", "$common\z-form.c", "$common\z-util.c", "$common\z-virt.c")
}

# Extra linker options. test_packet uses the server's command table, which
# points at command functions the test never calls or builds.
$linkopts = @{
    'test_packet' = '/link /FORCE:UNRESOLVED'
}

$failed = @()
foreach ($name in $suites.Keys) {
    $exe = Join-Path $out "$name.exe"
    $src = ($suites[$name] | ForEach-Object { "`"$_`"" }) -join ' '
    $cmd = "`"$vcvars`" >nul 2>nul && cl /nologo /W3 /wd4244 /wd4018 /wd4101 /wd4005 $defines /Fo`"$out\\`" /Fe`"$exe`" $src ws2_32.lib $($linkopts[$name])"
    Write-Host "== $name"
    cmd /c $cmd | Where-Object { $_ -notmatch '^\S+\.c$' -and $_ -notmatch 'LNK4006|LNK4088|unresolved external symbol' } | ForEach-Object { Write-Host "   $_" }
    if ($LASTEXITCODE -ne 0) { Write-Host "   (did not compile)"; $failed += $name; continue }
    & $exe
    if ($LASTEXITCODE -ne 0) { $failed += $name }
}

if (-not $NoSmoke) {
    Write-Host "== server-smoke"
    & "$tests\smoke\server-smoke.ps1"
    if ($LASTEXITCODE -ne 0) { $failed += 'server-smoke' }

    # Scenarios: a test server (TEST_COMMANDS on) and a character playing
    # on real levels (tests\scenario)
    foreach ($s in Get-ChildItem (Join-Path $tests 'scenario') -Filter '*.ps1' | Where-Object { $_.Name -ne 'harness.ps1' }) {
        Write-Host "== scenario: $($s.BaseName)"
        & $s.FullName
        if ($LASTEXITCODE -ne 0) { $failed += $s.BaseName }
    }
}

if ($failed.Count) {
    Write-Host "FAILED: $($failed -join ', ')"
    exit 1
}
Write-Host "All test suites passed."
exit 0
