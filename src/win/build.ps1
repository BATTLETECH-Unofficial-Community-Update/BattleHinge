<#
.SYNOPSIS
  Builds BattleHinge Windows x64 winhttp.dll proxy supporting both Unity Mono and Unity 7 CoreCLR.
.PARAMETER Out
  Output path for winhttp.dll. Default: build\win\winhttp.dll beside repo root.
#>
param([string]$Out)
$ErrorActionPreference = 'Stop'

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (-not (Test-Path $vswhere)) { throw "vswhere not found at ${vswhere}: install Visual Studio with C++ x64 tools." }
$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { throw 'No Visual Studio installation with C++ x64 tools found.' }
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'

$repoRoot = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
$srcRoot = Join-Path $repoRoot 'src'
$work = Join-Path $repoRoot 'build\win-obj'
New-Item -ItemType Directory -Force -Path $work | Out-Null

if (-not $Out) {
    $outDir = Join-Path $repoRoot 'build\win'
    New-Item -ItemType Directory -Force -Path $outDir | Out-Null
    $Out = Join-Path $outDir 'winhttp.dll'
} else {
    $outParent = Split-Path $Out -Parent
    if ($outParent) { New-Item -ItemType Directory -Force -Path $outParent | Out-Null }
}

$names = @(Get-Content (Join-Path $PSScriptRoot 'winhttp-exports.txt') | Where-Object { $_ -match '\S' } | ForEach-Object { $_.Trim() })
$asm = @('OPTION CASEMAP:NONE', 'EXTERN bh_proxy_ptrs:QWORD', '.code')
$def = @('LIBRARY winhttp', 'EXPORTS')
$hdr = @("#define BH_PROXY_COUNT $($names.Count)", 'static const char *bh_proxy_names[BH_PROXY_COUNT] = {')
for ($i = 0; $i -lt $names.Count; $i++) {
    $n = $names[$i]
    $asm += "$n PROC", "    jmp QWORD PTR [bh_proxy_ptrs + $(8 * $i)]", "$n ENDP"
    $def += $(if ($n -like 'Dll*') { "    $n PRIVATE" } else { "    $n" })
    $hdr += "    `"$n`","
}
$asm += 'END'
$hdr += '};'

$enc = New-Object Text.UTF8Encoding $false
[IO.File]::WriteAllText((Join-Path $work 'proxy.asm'), (($asm -join "`n") + "`n"), $enc)
[IO.File]::WriteAllText((Join-Path $work 'winhttp.def'), (($def -join "`n") + "`n"), $enc)
[IO.File]::WriteAllText((Join-Path $work 'proxy_names.h'), (($hdr -join "`n") + "`n"), $enc)

$cFiles = @(
    (Join-Path $srcRoot 'log.c'),
    (Join-Path $srcRoot 'config.c'),
    (Join-Path $srcRoot 'mono_hook.c'),
    (Join-Path $srcRoot 'coreclr_hook.c'),
    (Join-Path $PSScriptRoot 'dllmain.c')
)
$cArgs = ($cFiles | ForEach-Object { "`"$_`"" }) -join ' '
$outFull = [IO.Path]::GetFullPath($Out)
$cmd = "call `"$vcvars`" >nul && cd /d `"$work`" && ml64 /nologo /c proxy.asm && " +
       "cl /nologo /O2 /W3 /WX /MT /LD /D_CRT_SECURE_NO_WARNINGS /I`"$work`" $cArgs proxy.obj /link /DEF:winhttp.def /OUT:`"$outFull`""
cmd /c $cmd
if ($LASTEXITCODE) { throw "BattleHinge Windows build failed (exit $LASTEXITCODE)." }
Write-Output $outFull
