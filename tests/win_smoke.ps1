$ErrorActionPreference = 'Stop'

$repoRoot = Split-Path $PSScriptRoot -Parent
$buildDir = Join-Path $repoRoot 'build\win'
$winhttp = Join-Path $buildDir 'winhttp.dll'

Write-Output '=== 1. BUILD winhttp.dll ==='
& (Join-Path $repoRoot 'src\win\build.ps1') -Out $winhttp | Out-Null
if (-not (Test-Path $winhttp)) { throw 'winhttp.dll missing after build' }

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'

Write-Output '=== 2. PE EXPORT & IMPORT AUDIT ==='
$dumpOut = Join-Path $buildDir 'dumpbin.txt'
$cmdDump = "call `"$vcvars`" >nul && dumpbin /EXPORTS /IMPORTS `"$winhttp`" > `"$dumpOut`""
cmd /c $cmdDump
if ($LASTEXITCODE) { throw "dumpbin failed ($LASTEXITCODE)" }

$dumpText = Get-Content -LiteralPath $dumpOut -Raw
$expectedExports = @(Get-Content (Join-Path $repoRoot 'src\win\winhttp-exports.txt') | Where-Object { $_ -match '\S' })
if ($dumpText -notmatch "(\d+)\s+number of names") { throw 'Could not read PE export count' }
$actualCount = [int]$Matches[1]
if ($actualCount -ne $expectedExports.Count) {
    throw "Export count mismatch: got $actualCount, expected $($expectedExports.Count)"
}

$imports = @([regex]::Matches($dumpText, '(?m)^\s+([A-Za-z0-9_.-]+\.dll)\s*$') | ForEach-Object { $_.Groups[1].Value })
if ($imports.Count -ne 1 -or $imports[0] -ine 'KERNEL32.dll') {
    throw "Expected KERNEL32.dll import only, found: $($imports -join ', ')"
}
Write-Output "PASS`tpe-exports=$actualCount pe-imports=$($imports -join ',')"

Write-Output '=== 3. UNIT TESTS (test_core.exe) ==='
$srcRoot = Join-Path $repoRoot 'src'
$testExe = Join-Path $buildDir 'test_core.exe'
$testObjDir = Join-Path $repoRoot 'build\win-obj-test'
New-Item -ItemType Directory -Force -Path $testObjDir | Out-Null
$cmdUnit = "call `"$vcvars`" >nul && cd /d `"$testObjDir`" && cl /nologo /O2 /W3 /WX /D_CRT_SECURE_NO_WARNINGS " +
           "`"$srcRoot\log.c`" `"$srcRoot\config.c`" `"$srcRoot\mono_hook.c`" `"$srcRoot\coreclr_hook.c`" " +
           "`"$PSScriptRoot\test_core.c`" /Fe:`"$testExe`""
cmd /c $cmdUnit
if ($LASTEXITCODE) { throw "test_core compilation failed ($LASTEXITCODE)" }
& $testExe
if ($LASTEXITCODE) { throw "test_core failed ($LASTEXITCODE)" }

Write-Output '=== 4. LIVE WINHTTP PROXY PROBE ==='
$probeDir = Join-Path $repoRoot 'build\win-probe'
if (Test-Path $probeDir) { Remove-Item -Recurse -Force $probeDir }
New-Item -ItemType Directory -Force -Path $probeDir | Out-Null
Copy-Item -Force $winhttp (Join-Path $probeDir 'winhttp.dll')
[IO.File]::WriteAllText((Join-Path $probeDir 'battlehinge_config.ini'), "[General]`r`nenabled=false`r`n", (New-Object Text.UTF8Encoding $false))

$probeExe = Join-Path $probeDir 'win_proxy_probe.exe'
$cmdProbe = "call `"$vcvars`" >nul && cd /d `"$probeDir`" && cl /nologo /O2 /W3 /WX /MT `"$PSScriptRoot\win_proxy_probe.c`" /link winhttp.lib /OUT:`"$probeExe`""
cmd /c $cmdProbe
if ($LASTEXITCODE) { throw "win_proxy_probe build failed ($LASTEXITCODE)" }

Push-Location $probeDir
try {
    & $probeExe
    if ($LASTEXITCODE) { throw "win_proxy_probe failed ($LASTEXITCODE)" }
    $logText = Get-Content -LiteralPath (Join-Path $probeDir 'battlehinge.log') -Raw
    if ($logText -notmatch 'loaded,\s*(\d+)\s+of\s+92\s+exports\s+resolved') {
        throw "Unexpected proxy log (missing export count):`n$logText"
    }
    $resolvedCount = [int]$Matches[1]
    if ($resolvedCount -lt 85 -or $logText -notmatch 'mods off') {
        throw "Unexpected proxy log:`n$logText"
    }
    Write-Output "PASS	winhttp-proxy-log-verified ($resolvedCount/92 resolved, mods off)"
} finally {
    Pop-Location
}

Write-Output 'WIN SMOKE RESULT: PASS'
