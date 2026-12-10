# Checks the hang watch (app/HangWatch.cpp) and the safe start (app/StartGuard.cpp) in invisible --automation
# instances: nothing is shown, no focus is taken, nothing is audible, only PIDs started here are stopped.
#
#   hang      the window's thread stops for 6 s (the "hang" test verb): a report appears, the marker is
#             cleared when the window answers again; a second instance that is killed while frozen leaves the
#             marker, and the next start says so
#   safe      two starts that end in a crash (--crash-test), then a start that puts the settings aside, says
#             so, and a start after it that is normal again
#
# Usage: powershell -File tools\dev\stability-check.ps1 [-Exe build\Moonbow.exe] [-Work $env:TEMP\mb-stability]
# Prints PASS/FAIL per check; the exit code is the number of failures.
[CmdletBinding()]
param([string]$Exe = "", [string]$Work = "$env:TEMP\mb-stability")
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
if (-not $Exe) { $Exe = Join-Path $here '..\..\build\Moonbow.exe' }
$Exe = (Resolve-Path $Exe).Path
if (Test-Path $Work) { Remove-Item -Recurse -Force $Work }
New-Item -ItemType Directory -Force "$Work\lib" | Out-Null
$failures = 0
$started = New-Object System.Collections.Generic.List[int]

function Check([string]$what, [bool]$ok, [string]$detail = '') {
  if ($ok) { "PASS $what" + $(if ($detail) { " ($detail)" }) } else { $script:failures++; "FAIL $what" + $(if ($detail) { " ($detail)" }) }
}
function Launch([string]$data, [hashtable]$vars, [switch]$Fresh, [string]$settings = '{"general.language":"en"}') {
  foreach ($k in $vars.Keys) { Set-Item "Env:$k" $vars[$k] }
  try {
    $a = @{ DataDir = $data; Exe = $Exe; Library = "$Work\lib"; Settings = $settings }
    if ($Fresh) { $a.Fresh = $true }
    $out = & "$here\launch.ps1" @a
  } finally { foreach ($k in $vars.Keys) { Remove-Item "Env:$k" -ErrorAction SilentlyContinue } }
  $procId = [int]($out | Select-Object -Last 1)
  $started.Add($procId)
  for ($i = 0; $i -lt 60; $i++) {
    try { & "$here\command.ps1" -ProcessId $procId -Command 'state' -TimeoutMs 4000 -Quiet; if ($LASTEXITCODE -eq 0) { break } } catch {}
    Start-Sleep -Milliseconds 500
  }
  $procId
}
function Cmd([int]$procId, [string]$text, [int]$ms = 20000) { & "$here\command.ps1" -ProcessId $procId -Command $text -TimeoutMs $ms }
function WaitFor([scriptblock]$probe, [int]$ms) {
  $deadline = (Get-Date).AddMilliseconds($ms)
  while ((Get-Date) -lt $deadline) { if (& $probe) { return $true }; Start-Sleep -Milliseconds 200 }
  $false
}
# True when the minidump's thread list (stream type 3) has a thread with this id.
function DumpHasThread([string]$path, [uint32]$tid) {
  $b = [IO.File]::ReadAllBytes($path)
  $streams = [BitConverter]::ToUInt32($b, 8); $dir = [BitConverter]::ToUInt32($b, 12)
  for ($i = 0; $i -lt $streams; $i++) {
    if ([BitConverter]::ToUInt32($b, $dir + 12 * $i) -ne 3) { continue }
    $rva = [BitConverter]::ToUInt32($b, $dir + 12 * $i + 8)
    $count = [BitConverter]::ToUInt32($b, $rva)
    for ($k = 0; $k -lt $count; $k++) { if ([BitConverter]::ToUInt32($b, $rva + 4 + 48 * $k) -eq $tid) { return $true } }
  }
  $false
}
function Tree([int]$procId) { Cmd $procId 'dump' | Out-Null; Get-Content -Raw "$env:TEMP\moonbow-tree-$procId.txt" }

try {
  # ---- the hang watch ------------------------------------------------------------------------------
  $data = "$Work\data-hang"
  $logs = "$data\logs"
  $m = Launch $data @{ MOONBOW_TEST_HANGWATCH = '500,1000' } -Fresh
  Cmd $m 'wait-idle' 40000 | Out-Null
  Check 'a window that answers is not reported' (-not (Test-Path "$logs\hang-*.txt"))
  $null = & "$here\command.ps1" -ProcessId $m -Command 'hang 6000' -TimeoutMs 500 -Quiet 2>$null
  $made = WaitFor { (Test-Path "$logs\hung") -and ((Get-ChildItem "$logs\hang-*.dmp" -ErrorAction SilentlyContinue | Measure-Object).Count -ge 1) } 20000
  Check 'a frozen window is reported (marker, .dmp and .txt)' ($made -and (Test-Path "$logs\hang-*.txt"))
  $dmp = Get-ChildItem "$logs\hang-*.dmp" -ErrorAction SilentlyContinue | Select-Object -First 1
  if ($dmp) {
    $sig = [Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes($dmp.FullName)[0..3])
    Check 'the dump is a minidump with the stacks in it' ($sig -eq 'MDMP' -and $dmp.Length -gt 60KB) ('{0} KB' -f [int]($dmp.Length / 1KB))
  } else { Check 'the dump is a minidump with the stacks in it' $false 'no .dmp' }
  $txt = Get-ChildItem "$logs\hang-*.txt" -ErrorAction SilentlyContinue | Select-Object -First 1
  $tid = if ($txt -and (Get-Content -Raw $txt.FullName) -match 'its thread is (\d+)') { [uint32]$Matches[1] } else { 0 }
  Check 'the report names the window thread, and that thread is in the dump' ($tid -ne 0 -and $dmp -and (DumpHasThread $dmp.FullName $tid)) "thread $tid"
  $cleared = WaitFor { -not (Test-Path "$logs\hung") } 15000
  Check 'the window answers again: the marker is cleared' $cleared
  Check 'and the window works after it' ((Cmd $m 'state' 8000 | Select-Object -First 1) -match '^ok')
  Stop-Process -Id $m -Force -ErrorAction SilentlyContinue
  Wait-Process -Id $m -Timeout 10 -ErrorAction SilentlyContinue
  $hangReports = (Get-ChildItem "$logs\hang-*.dmp" | Measure-Object).Count
  Check 'one report for one hang' ($hangReports -eq 1) "$hangReports"

  # a session that ends while frozen: the next start says so
  $data2 = "$Work\data-hang2"
  $m2 = Launch $data2 @{ MOONBOW_TEST_HANGWATCH = '500,1000' } -Fresh
  Cmd $m2 'wait-idle' 40000 | Out-Null
  $null = & "$here\command.ps1" -ProcessId $m2 -Command 'hang 60000' -TimeoutMs 500 -Quiet 2>$null
  $marked = WaitFor { Test-Path "$data2\logs\hung" } 20000
  Check 'a long freeze leaves the marker' $marked ((Get-ChildItem "$data2\logs" -ErrorAction SilentlyContinue | ForEach-Object { $_.Name }) -join ', ')
  Stop-Process -Id $m2 -Force -ErrorAction SilentlyContinue
  Wait-Process -Id $m2 -Timeout 10 -ErrorAction SilentlyContinue
  $m3 = Launch $data2 @{}
  Cmd $m3 'wait-idle' 40000 | Out-Null
  $said = WaitFor { (Tree $m3) -match 'stopped responding last time' } 8000
  Check 'the next start says it stopped responding' $said
  Check 'and says it once' (-not (Test-Path "$data2\logs\hung"))
  Stop-Process -Id $m3 -Force -ErrorAction SilentlyContinue
  Wait-Process -Id $m3 -Timeout 10 -ErrorAction SilentlyContinue

  # ---- the safe start --------------------------------------------------------------------------------
  $data3 = "$Work\data-safe"
  # A first instance only to have a settings file with something of the person's in it (test runs leave no
  # start marker without MOONBOW_TEST_SAFESTART).
  $first = Launch $data3 @{} -Fresh -settings '{"general.language":"en","general.theme":"light"}'
  Stop-Process -Id $first -Force -ErrorAction SilentlyContinue
  Wait-Process -Id $first -Timeout 10 -ErrorAction SilentlyContinue
  Check 'the settings file exists to be put aside' ((Test-Path "$data3\settings.json") -and -not (Test-Path "$data3\starting"))

  $env:MOONBOW_TEST_SAFESTART = '1'
  try {
    for ($i = 1; $i -le 2; $i++) {
      $p = Start-Process $Exe -ArgumentList '--automation', '--new-instance', '--data-dir', "`"$data3`"", '--crash-test' -PassThru -WindowStyle Hidden
      $started.Add($p.Id)
      $null = $p.WaitForExit(30000)
    }
  } finally { Remove-Item Env:MOONBOW_TEST_SAFESTART -ErrorAction SilentlyContinue }
  $count = if (Test-Path "$data3\starting") { (Get-Content -Raw "$data3\starting").Trim() } else { '' }
  Check 'two starts that crashed leave their mark' ($count -eq '2') "marker = '$count'"
  Check 'the settings are still there while the starts were normal' (Test-Path "$data3\settings.json")

  $aside = $null
  $s = Launch $data3 @{ MOONBOW_TEST_SAFESTART = '1' } -settings '{"general.language":"en"}'
  Cmd $s 'wait-idle' 40000 | Out-Null
  $aside = Get-ChildItem "$data3\settings.before-safe-*.json" -ErrorAction SilentlyContinue | Select-Object -First 1
  Check 'the third start puts the settings aside' ($null -ne $aside)
  Check 'the old settings are in that file' ($aside -and (Get-Content -Raw $aside.FullName) -match '"light"')
  $told = WaitFor { (Tree $s) -match 'settings\.before-safe-' } 6000
  Check 'and says so' $told
  $cleared = WaitFor { -not (Test-Path "$data3\starting") } 14000
  Check 'a few seconds after the window is up the mark is gone' $cleared
  Stop-Process -Id $s -Force -ErrorAction SilentlyContinue
  Wait-Process -Id $s -Timeout 10 -ErrorAction SilentlyContinue

  $before = (Get-ChildItem "$data3\settings.before-safe-*.json" | Measure-Object).Count
  $n = Launch $data3 @{ MOONBOW_TEST_SAFESTART = '1' } -settings '{"general.language":"en"}'
  Cmd $n 'wait-idle' 40000 | Out-Null
  $after = (Get-ChildItem "$data3\settings.before-safe-*.json" | Measure-Object).Count
  Check 'the start after it is normal again' ($after -eq $before) "$before -> $after files"
  Stop-Process -Id $n -Force -ErrorAction SilentlyContinue
  Wait-Process -Id $n -Timeout 10 -ErrorAction SilentlyContinue
} finally {
  foreach ($id in $started) { Stop-Process -Id $id -Force -ErrorAction SilentlyContinue }
}
"$failures failure(s)"
exit $failures
