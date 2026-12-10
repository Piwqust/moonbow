# Checks the hang watch (app/HangWatch.cpp) and the safe start (app/StartGuard.cpp) in invisible --automation
# instances: nothing is shown, no focus is taken, nothing is audible, only PIDs started here are stopped.
#
#   hang      the window's thread stops for 6 s (the "hang" test verb): a report appears, the marker is
#             cleared when the window answers again; a second instance that is killed while frozen leaves the
#             marker, and the next start says so
#   safe      two starts that end in a crash (--crash-test), then a start that puts the settings aside, says
#             so, and a start after it that is normal again
#   device    the sound output goes away ("sim audio-lost <form factor>", app/AudioDevice.cpp): headphones
#             pause, a screen's sound does not, nor does anything while the setting is off
#   resume    the PC wakes ("sim resume") while playback is said to sit still (MOONBOW_TEST_RESUME_STALL): the
#             sound output is opened again, then a seek to the same place, and playback goes on
#   gpu       the graphics device is lost three times ("sim gpu-lost": the next Present fails as a removed device
#             would): it is made again, the window is drawn as before (compared with a screenshot), playback goes
#             on; and a display change ("sim display", WM_DISPLAYCHANGE) leaves the colour plan and the picture alone
#             (Not covered: a real driver reset, and the video window, which mpv draws with a device of its own.)
#
# Usage: powershell -File tools\dev\stability-check.ps1 [-Exe build\Moonbow.exe] [-Work $env:TEMP\mb-stability]
# Prints PASS/FAIL per check; the exit code is the number of failures.
[CmdletBinding()]
param([string]$Exe = "", [string]$Work = "$env:TEMP\mb-stability", [string]$Ffmpeg = "C:\ProgramData\chocolatey\bin\ffmpeg.exe")
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
if (-not $Exe) { $Exe = Join-Path $here '..\..\build\Moonbow.exe' }
$Exe = (Resolve-Path $Exe).Path
# The folder is emptied first, so it must be one inside %TEMP% (never %TEMP% itself, never a folder of yours).
$tempRoot = [IO.Path]::GetFullPath($env:TEMP).TrimEnd('\') + '\'
$workFull = [IO.Path]::GetFullPath($Work).TrimEnd('\') + '\'
if (-not $workFull.StartsWith($tempRoot, [StringComparison]::OrdinalIgnoreCase) -or $workFull -eq $tempRoot) {
  throw "-Work must be a folder inside $env:TEMP: it is emptied first ($Work is not)"
}
if (Test-Path $Work) { Remove-Item -Recurse -Force $Work }
New-Item -ItemType Directory -Force "$Work\lib" | Out-Null
$failures = 0
$started = New-Object System.Collections.Generic.List[int]

# A Moonbow this script started, and only while its PID is still that process: a PID is handed out again once its
# process is gone, and a stray Stop-Process must never end somebody else's.
function StopInstance([int]$procId) {
  $null = $started.Remove($procId)
  Get-Process -Id $procId -ErrorAction SilentlyContinue | Where-Object { $_.ProcessName -eq 'Moonbow' } |
    Stop-Process -Force -ErrorAction SilentlyContinue
}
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
  StopInstance $m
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
  StopInstance $m2
  Wait-Process -Id $m2 -Timeout 10 -ErrorAction SilentlyContinue
  $m3 = Launch $data2 @{}
  Cmd $m3 'wait-idle' 40000 | Out-Null
  $said = WaitFor { (Tree $m3) -match 'stopped responding last time' } 8000
  Check 'the next start says it stopped responding' $said
  Check 'and says it once' (-not (Test-Path "$data2\logs\hung"))
  StopInstance $m3
  Wait-Process -Id $m3 -Timeout 10 -ErrorAction SilentlyContinue

  # ---- the safe start --------------------------------------------------------------------------------
  $data3 = "$Work\data-safe"
  # A first instance only to have a settings file with something of the person's in it (test runs leave no
  # start marker without MOONBOW_TEST_SAFESTART).
  $first = Launch $data3 @{} -Fresh -settings '{"general.language":"en","general.theme":"light"}'
  StopInstance $first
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
  StopInstance $s
  Wait-Process -Id $s -Timeout 10 -ErrorAction SilentlyContinue

  $before = (Get-ChildItem "$data3\settings.before-safe-*.json" | Measure-Object).Count
  $n = Launch $data3 @{ MOONBOW_TEST_SAFESTART = '1' } -settings '{"general.language":"en"}'
  Cmd $n 'wait-idle' 40000 | Out-Null
  $after = (Get-ChildItem "$data3\settings.before-safe-*.json" | Measure-Object).Count
  Check 'the start after it is normal again' ($after -eq $before) "$before -> $after files"
  StopInstance $n
  Wait-Process -Id $n -Timeout 10 -ErrorAction SilentlyContinue

  # ---- the sound device and the wake-up --------------------------------------------------------------
  $clip = "$Work\lib\clip.mp4"
  & $Ffmpeg -y -loglevel error -f lavfi -i 'color=c=0x202020:s=160x90:r=10' -f lavfi -i 'anullsrc=r=44100:cl=mono' -t 300 `
    -c:v libx264 -preset ultrafast -pix_fmt yuv420p -c:a aac -b:a 16k $clip
  $data4 = "$Work\data-device"
  $d = Launch $data4 @{ MOONBOW_TEST_RESUME_STALL = '1' } -Fresh
  Cmd $d 'wait-idle' 40000 | Out-Null
  $null = Cmd $d "open $clip"
  function IsPlaying() { $s = (Cmd $d 'state' 8000) -join "`n"; ($s -match 'file=1') -and ($s -match 'paused=0') }
  function IsPaused() { $s = (Cmd $d 'state' 8000) -join "`n"; ($s -match 'file=1') -and ($s -match 'paused=1') }
  function Pos() { $l = Cmd $d 'prop time-pos' 8000 | Where-Object { $_ -like 'time-pos=*' } | Select-Object -First 1; if ($l) { [double]($l -replace 'time-pos=', '') } else { -1 } }
  $up = WaitFor { IsPlaying } 20000
  Check 'a file plays' $up
  $logText = { Get-Content -Raw "$data4\logs\moonbow.log" -ErrorAction SilentlyContinue }
  Check 'the watcher registered with Windows' ((& $logText) -match 'audio device: watching, registered')

  $null = Cmd $d 'sim audio-lost 3'   # headphones
  Check 'headphones disconnected: paused' (WaitFor { IsPaused } 6000)
  Check '... with a toast that says so' ((Tree $d) -match 'audio device was disconnected')
  $null = Cmd $d 'action playback.play_pause'
  Check 'the person plays again, and it stays playing' ((WaitFor { IsPlaying } 6000) -and -not (WaitFor { IsPaused } 3000))
  $null = Cmd $d 'sim audio-lost 9'   # a screen's audio (HDMI, DisplayPort)
  Check 'a screen going to sleep does not pause' (-not (WaitFor { IsPaused } 3000))
  $null = Cmd $d 'set playback.pauseOnDeviceLoss false'
  $null = Cmd $d 'sim audio-lost 3'
  Check 'with the setting off nothing pauses' (-not (WaitFor { IsPaused } 3000))
  $null = Cmd $d 'set playback.pauseOnDeviceLoss true'

  # The output is the device mpv plays through (audio-device, which the player panel changes without touching the
  # setting), not what the setting says. "sim audio-gone" judges an endpoint that went away the way a real one is,
  # with a real device of this PC picked as the panel's choice.
  $listLine = Cmd $d 'prop audio-device-list' 8000 | Where-Object { $_ -like 'audio-device-list=*' } | Select-Object -First 1
  # Assigned first: Windows PowerShell 5.1 hands a JSON array on as one object, and Where-Object would see the whole list.
  $allDevices = if ($listLine) { ($listLine -replace '^audio-device-list=', '') | ConvertFrom-Json }
  $pick = $allDevices | Where-Object { $_.name -like 'wasapi/*' } | Select-Object -First 1
  if ($pick) {
    # Windows' id of the endpoint: mpv names it "wasapi/{guid}", Windows "{0.0.0.00000000}.{guid}".
    $endpoint = '{0.0.0.00000000}.' + ($pick.name -replace '^wasapi/', '')
    # mpv takes the new device a moment after it is asked, so the test waits until the property says so.
    function ChooseDevice([string]$name) {
      $null = Cmd $d "sim audio-device $name"
      $null = WaitFor { ((Cmd $d 'prop audio-device' 4000) -join ' ') -like "*audio-device=$name" } 6000
    }
    ChooseDevice $pick.name
    $null = Cmd $d "sim audio-gone $endpoint 3 0"
    Check 'the device the panel chose goes away (it is not the default): paused' (WaitFor { IsPaused } 6000)
    $null = Cmd $d 'action playback.play_pause'
    $null = WaitFor { IsPlaying } 6000
    $null = Cmd $d 'sim audio-gone {0.0.0.00000000}.{00000000-0000-0000-0000-000000000000} 3 1'
    Check 'another device going away, even one called the default, does not pause' (-not (WaitFor { IsPaused } 3000))
    ChooseDevice 'auto'
    $null = Cmd $d "sim audio-gone $endpoint 3 0"
    Check 'with the system default chosen again, a device that is not the default does not pause' (-not (WaitFor { IsPaused } 3000))
    $null = Cmd $d 'sim audio-gone {0.0.0.00000000}.{00000000-0000-0000-0000-000000000000} 3 1'
    Check 'and the default going away does' (WaitFor { IsPaused } 6000)
    $null = Cmd $d 'action playback.play_pause'
    $null = WaitFor { IsPlaying } 6000
  } else {
    'SKIP no WASAPI output device on this PC: the panel-chosen device was not checked'
  }

  $null = Cmd $d 'sim resume'
  $both = WaitFor { (& $logText) -match 'still sitting, seeking to where it is' } 20000
  Check 'a wake-up with playback sitting still: the sound output is opened again, then a seek' ($both -and ((& $logText) -match 'opening the sound output again'))
  $p0 = Pos; Start-Sleep -Seconds 3; $p1 = Pos
  Check 'and playback goes on' ((IsPlaying) -and $p1 -gt $p0 + 2) ('{0:N1} -> {1:N1} s' -f $p0, $p1)
  StopInstance $d
  Wait-Process -Id $d -Timeout 10 -ErrorAction SilentlyContinue

  # ---- the graphics device and the screen ------------------------------------------------------------
  # "sim gpu-lost" makes the next Present fail as a removed device would: the surface is dropped, the device
  # and everything on it is made again, the windows rebuild their swap chains. Three times in a row. The
  # window is compared with a screenshot (PrintWindow, DirectComposition included) from before.
  Add-Type -AssemblyName System.Drawing
  function PicStats([string]$a, [string]$b) {
    $shrink = { param($path) $img = [System.Drawing.Image]::FromFile($path); $bmp = New-Object System.Drawing.Bitmap $img, 48, 27; $img.Dispose(); $bmp }
    $x = & $shrink $a; $y = & $shrink $b
    $sum = 0.0; $lum = New-Object System.Collections.Generic.List[double]
    for ($i = 0; $i -lt 27; $i++) { for ($j = 0; $j -lt 48; $j++) {
      $p = $x.GetPixel($j, $i); $q = $y.GetPixel($j, $i)
      $sum += [math]::Abs($p.R - $q.R) + [math]::Abs($p.G - $q.G) + [math]::Abs($p.B - $q.B)
      $lum.Add(0.3 * $q.R + 0.59 * $q.G + 0.11 * $q.B)
    } }
    $x.Dispose(); $y.Dispose()
    $mean = ($lum | Measure-Object -Average).Average
    $var = ($lum | ForEach-Object { ($_ - $mean) * ($_ - $mean) } | Measure-Object -Average).Average
    [pscustomobject]@{ Diff = $sum / (48 * 27 * 3); Spread = [math]::Sqrt($var) }
  }
  $data5 = "$Work\data-gpu"
  $g = Launch $data5 @{} -Fresh
  Cmd $g 'wait-idle' 40000 | Out-Null
  $null = Cmd $g "open $clip"
  $null = WaitFor { ((Cmd $g 'state' 8000) -join "`n") -match 'file=1' } 20000
  $null = Cmd $g 'action playback.play_pause'   # paused: the picture holds still
  $null = Cmd $g 'wait-idle' 20000
  $gpuLog = { Get-Content -Raw "$data5\logs\moonbow.log" -ErrorAction SilentlyContinue }
  $shot = { param($n) $null = & "$here\capture.ps1" -ProcessId $g -Out "$Work\gpu-$n.png"; "$Work\gpu-$n.png" }
  $before = & $shot 'before'
  $lost0 = ([regex]::Matches((& $gpuLog), 'gpu: device lost')).Count
  $made0 = ([regex]::Matches((& $gpuLog), 'gpu: .*, \d+ MB, vendor')).Count
  for ($round = 1; $round -le 3; $round++) {
    $null = Cmd $g 'sim gpu-lost'
    $lostSeen = WaitFor { ([regex]::Matches((& $gpuLog), 'gpu: device lost')).Count -ge $lost0 + $round } 8000
    $madeSeen = WaitFor { ([regex]::Matches((& $gpuLog), 'gpu: .*, \d+ MB, vendor')).Count -ge $made0 + $round } 8000
    Check "loss $round of 3: the device is lost and made again" ($lostSeen -and $madeSeen)
    $null = Cmd $g 'wait-idle' 20000
    $st = PicStats $before (& $shot "after$round")
    Check "loss ${round}: the window is drawn again as it was" ($st.Diff -lt 8 -and $st.Spread -gt 4) ('difference {0:N1}, spread {1:N1}' -f $st.Diff, $st.Spread)
  }
  $null = Cmd $g 'action playback.play_pause'
  $q0 = (Cmd $g 'prop time-pos' 8000 | Where-Object { $_ -like 'time-pos=*' } | Select-Object -First 1) -replace 'time-pos=', ''
  Start-Sleep -Seconds 2
  $q1 = (Cmd $g 'prop time-pos' 8000 | Where-Object { $_ -like 'time-pos=*' } | Select-Object -First 1) -replace 'time-pos=', ''
  Check 'after the losses playback goes on' ([double]$q1 -gt [double]$q0 + 1) ('{0} -> {1} s' -f $q0, $q1)

  # "sim display" is a WM_DISPLAYCHANGE: a screen came, went or changed its mode (HDR switched, a profile).
  $null = Cmd $g 'action playback.play_pause'
  $null = Cmd $g 'wait-idle' 20000
  $plan0 = (Cmd $g 'color') -join "`n"
  $null = Cmd $g 'sim display'
  Check 'a display change is noted in the log' (WaitFor { (& $gpuLog) -match 'display change: 1920x1080' } 5000)
  $null = Cmd $g 'wait-idle' 20000
  $plan1 = (Cmd $g 'color') -join "`n"
  $reads = { param($t) [int][regex]::Match($t, 'screenReads=(\d+)').Groups[1].Value }
  Check 'the colour code read the screen again' ((& $reads $plan1) -gt (& $reads $plan0)) ('{0} -> {1}' -f (& $reads $plan0), (& $reads $plan1))
  Check 'and the colour plan is the same afterwards' (($plan0 -replace 'screenReads=\d+', '') -eq ($plan1 -replace 'screenReads=\d+', ''))
  $st = PicStats $before (& $shot 'display')
  Check 'and the window looks the same' ($st.Diff -lt 8 -and $st.Spread -gt 4) ('difference {0:N1}, spread {1:N1}' -f $st.Diff, $st.Spread)
  StopInstance $g
  Wait-Process -Id $g -Timeout 10 -ErrorAction SilentlyContinue

  # ---- the background worker (audio/WorkerClient.cpp) ----------------------------------------------------------
  # The library loudness scan decodes in a second process. Four songs: two good, one that makes the worker crash and
  # one that makes it hang (test hooks: the file name says which; the time limit is 6 s here). The crash is the song's
  # doing and is kept as "cannot be measured"; the hang is only a time-out, which is not: it is left out of the store,
  # and the scan that follows it by itself does not try it again at once (that would never end).
  $music = "$Work\lib\music"
  New-Item -ItemType Directory -Force $music | Out-Null
  foreach ($n in 'good1', 'good2', 'crashme', 'hangme') {
    & $Ffmpeg -y -loglevel error -f lavfi -i 'sine=frequency=440:duration=12' -c:a libmp3lame -b:a 48k "$music\$n.mp3"
  }
  $data6 = "$Work\data-worker"
  $w = Launch $data6 @{ MOONBOW_TEST_WORKER_CRASH = 'crashme'; MOONBOW_TEST_WORKER_HANG = 'hangme'; MOONBOW_TEST_WORKER_DEADLINE = '6' } `
    -Fresh -settings '{"general.language":"en","audio.loudnessScanNew":true}'
  $wlog = { Get-Content -Raw "$data6\logs\moonbow.log" -ErrorAction SilentlyContinue }
  $scanned = WaitFor { (& $wlog) -match 'loudness scan: 4 of 4 songs' } 90000
  Check 'the scan runs in a worker and measures all four songs through' $scanned
  $text = & $wlog
  Check 'the worker was started' ($text -match 'worker: started, process \d+')
  Check 'a song that crashes it is lost twice, and not given to it again' (($text -match 'lost on "crashme.mp3" \(code 0xC0000005\)') -and ($text -match '"crashme.mp3" took the worker down twice'))
  Check 'a song that hangs it is a time-out, skipped for now' ($text -match 'no answer in 6 s on "hangme.mp3", skipped for now')
  $store = Get-Content -Raw "$data6\loudness.json" | ConvertFrom-Json
  $kept = @{}
  foreach ($f in @($store.files)) { $kept[(Split-Path $f.path -Leaf)] = $f }
  Check 'the good songs have their loudness' (($kept['good1.mp3'].lufs -lt -5) -and ($kept['good2.mp3'].lufs -lt -5)) ('{0} and {1} LUFS' -f $kept['good1.mp3'].lufs, $kept['good2.mp3'].lufs)
  Check 'the one that crashed it is kept as "cannot be measured"' ($kept.ContainsKey('crashme.mp3') -and $null -eq $kept['crashme.mp3'].lufs)
  Check 'the one that only timed out is not kept at all' (-not $kept.ContainsKey('hangme.mp3'))
  Start-Sleep -Seconds 8   # the scan after it, by itself, must not go round the timed-out song again
  Check 'and no second scan goes after it in this session' (([regex]::Matches((& $wlog), 'loudness scan: \d+ of \d+ songs')).Count -eq 1)
  StopInstance $w
  Wait-Process -Id $w -Timeout 10 -ErrorAction SilentlyContinue
} finally {
  foreach ($id in @($started)) { StopInstance $id }
}
"$failures failure(s)"
exit $failures
