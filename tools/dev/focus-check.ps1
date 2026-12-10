# Checks "Pause when another app plays sound" (playback.pauseOnAudioFocus) against a real second
# process, in invisible --automation instances: nothing is shown, no focus is taken, nothing is audible
# (the streams are silence; the meter checks use 4 s of a tone at -50 dBFS).
#
# The second process is a hidden PowerShell playing a WAV with System.Media.SoundPlayer: another
# process with a running render session, which is all the watcher looks at. Moonbow runs with
# MOONBOW_TEST_AUDIOFOCUS: "state:powershell.exe" counts that program's running streams whatever
# the meter says (a busy PC has other streams), "meter" listens to the meter as in real use.
#
# Usage: powershell -File tools\dev\focus-check.ps1 [-Exe build\Moonbow.exe] [-Work $env:TEMP\mb-focus] [-Cpu]
#   -Cpu  also measures what the watcher costs (its own threads) while a file plays and while it is paused
#   -CpuOnly  only that
# Prints PASS/FAIL per check with the times in seconds; the exit code is the number of failures.
[CmdletBinding()]
param([string]$Exe = "", [string]$Work = "$env:TEMP\mb-focus", [string]$Ffmpeg = "C:\ProgramData\chocolatey\bin\ffmpeg.exe",
      [switch]$Cpu, [switch]$CpuOnly)
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
if (-not $Exe) { $Exe = Join-Path $here '..\..\build\Moonbow.exe' }
$Exe = (Resolve-Path $Exe).Path
$lib = "$Work\lib"
New-Item -ItemType Directory -Force "$Work\media", $lib | Out-Null

function Make([string]$path, [string[]]$ffArgs) {
  if (-not (Test-Path $path)) { & $Ffmpeg -y -loglevel error @ffArgs $path; if ($LASTEXITCODE) { throw "ffmpeg failed for $path" } }
  $path
}
$clip = Make "$lib\clip.mp4" @('-f', 'lavfi', '-i', 'color=c=0x202020:s=160x90:r=10', '-f', 'lavfi', '-i', 'anullsrc=r=44100:cl=mono',
                               '-t', '600', '-c:v', 'libx264', '-preset', 'ultrafast', '-pix_fmt', 'yuv420p', '-c:a', 'aac', '-b:a', '16k')
$zero8 = Make "$Work\media\zero8.wav" @('-f', 'lavfi', '-i', 'anullsrc=r=44100:cl=mono', '-t', '8', '-c:a', 'pcm_s16le')
$zeroBlip = Make "$Work\media\zero05.wav" @('-f', 'lavfi', '-i', 'anullsrc=r=44100:cl=mono', '-t', '0.5', '-c:a', 'pcm_s16le')
$tone50 = Make "$Work\media\tone-50db.wav" @('-f', 'lavfi', '-i', 'aevalsrc=0.00316*sin(2*PI*440*t):d=4:s=44100', '-c:a', 'pcm_s16le')
$tone60 = Make "$Work\media\tone-60db.wav" @('-f', 'lavfi', '-i', 'aevalsrc=0.001*sin(2*PI*440*t):d=4:s=44100', '-c:a', 'pcm_s16le')

# The second process: writes when its sound starts and when it is over (Unix ms), plays, exits.
$playScript = "$Work\play.ps1"
Set-Content -Encoding ASCII $playScript @'
param($wav, $stamp)
$p = New-Object System.Media.SoundPlayer $wav
$p.Load()
[IO.File]::WriteAllText("$stamp.start", [DateTimeOffset]::UtcNow.ToUnixTimeMilliseconds().ToString())
$p.PlaySync()
[IO.File]::WriteAllText("$stamp.end", [DateTimeOffset]::UtcNow.ToUnixTimeMilliseconds().ToString())
'@

Add-Type @"
using System; using System.Text; using System.Runtime.InteropServices;
public static class FocusCmd {
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [StructLayout(LayoutKind.Sequential)] public struct COPYDATASTRUCT { public IntPtr dwData; public int cbData; public IntPtr lpData; }
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc p, IntPtr l);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll")] public static extern IntPtr GetWindow(IntPtr h, uint cmd);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassName(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll", EntryPoint="SendMessageTimeoutW")]
  public static extern IntPtr SendMessageTimeout(IntPtr h, uint m, IntPtr w, ref COPYDATASTRUCT l, uint flags, uint ms, out IntPtr result);
  public static IntPtr FindMain(uint pid) {
    IntPtr found = IntPtr.Zero;
    EnumWindows((h, l) => { uint p; GetWindowThreadProcessId(h, out p);
      var c = new StringBuilder(64); GetClassName(h, c, 64);
      if (p == pid && c.ToString() == "MoonbowHost" && GetWindow(h, 4) == IntPtr.Zero) { found = h; return false; }
      return true; }, IntPtr.Zero);
    return found;
  }
  public static int Send(IntPtr h, string text, uint ms) {
    byte[] bytes = Encoding.Unicode.GetBytes(text + "\0");
    IntPtr mem = Marshal.AllocHGlobal(bytes.Length);
    try {
      Marshal.Copy(bytes, 0, mem, bytes.Length);
      var cds = new COPYDATASTRUCT { dwData = (IntPtr)0x4C554D, cbData = bytes.Length, lpData = mem };
      IntPtr result;
      if (SendMessageTimeout(h, 0x004A, IntPtr.Zero, ref cds, 2, ms, out result) == IntPtr.Zero) return -1;
      return result != IntPtr.Zero ? 1 : 0;
    } finally { Marshal.FreeHGlobal(mem); }
  }
}
"@

$failures = 0
$started = New-Object System.Collections.Generic.List[int]  # only what this script started is ever stopped
function Check([string]$name, [bool]$ok, [string]$detail = '') {
  if (-not $ok) { $script:failures++ }
  '{0} {1}{2}' -f ($(if ($ok) { 'PASS' } else { 'FAIL' }), $name, $(if ($detail) { " ($detail)" } else { '' }))
}
function NowMs { [DateTimeOffset]::UtcNow.ToUnixTimeMilliseconds() }
function Sec($ms) { if ($null -eq $ms) { 'never' } else { '{0:N2} s' -f ($ms / 1000.0) } }

function Send([int]$procId, [string]$text) {
  $h = [FocusCmd]::FindMain([uint32]$procId)
  if ($h -eq [IntPtr]::Zero) { return [pscustomobject]@{ Ok = $false; Reply = '' } }
  $res = [FocusCmd]::Send($h, $text, 5000)
  $reply = ''
  $f = Join-Path $env:TEMP "moonbow-cmd-$procId.txt"
  if ($res -ge 0 -and (Test-Path $f)) {
    $r = [IO.File]::ReadAllText($f, [Text.Encoding]::UTF8); $i = $r.IndexOf("`n")
    if ($i -ge 0) { $reply = $r.Substring($i + 1) }
  }
  [pscustomobject]@{ Ok = ($res -eq 1); Reply = $reply }
}
function Paused([int]$procId) { (Send $procId 'state').Reply -match '(?m)^paused=1' }
function Playing([int]$procId) { $r = (Send $procId 'state').Reply; ($r -match '(?m)^file=1') -and ($r -match '(?m)^paused=0') }
# The time (Unix ms) at which the condition was first seen, or $null after `ms`.
function WaitFor([scriptblock]$probe, [int]$ms) {  # not $cond: Holds' block reads its own $cond by dynamic scope
  $deadline = (NowMs) + $ms
  while ((NowMs) -lt $deadline) { if (& $probe) { return NowMs }; Start-Sleep -Milliseconds 40 }
  $null
}
function Holds([scriptblock]$cond, [int]$ms) { $null -eq (WaitFor { -not (& $cond) } $ms) }  # true all through `ms`

function Launch([string]$mode, [string]$name, [string]$settings = '{"playback.pauseOnAudioFocus":true}') {
  $env:MOONBOW_TEST_AUDIOFOCUS = $mode
  try {
    $out = & "$here\launch.ps1" -DataDir "$env:TEMP\mb-focus-data-$name" -Fresh -Exe $Exe -Library $lib `
      -Settings $settings $clip
  } finally { Remove-Item Env:MOONBOW_TEST_AUDIOFOCUS -ErrorAction SilentlyContinue }
  $procId = [int]($out | Select-Object -Last 1)
  $started.Add($procId)
  $null = WaitFor { Playing $procId } 30000
  if (-not (Playing $procId)) { throw "Moonbow $procId did not start playing the clip" }
  $procId
}

# Starts the second process; Done() waits for its sound to be over.
function PlayOther([string]$wav) {
  $stamp = "$Work\stamp-" + [guid]::NewGuid().ToString('N').Substring(0, 8)
  $p = Start-Process powershell -WindowStyle Hidden -PassThru -ArgumentList @('-NoProfile', '-NonInteractive', '-File', $playScript, $wav, $stamp)
  $started.Add($p.Id)
  [pscustomobject]@{ Stamp = $stamp; Proc = $p }
}
function StampOf($s, [string]$kind, [int]$ms) {
  $f = "$($s.Stamp).$kind"
  $t = WaitFor { Test-Path $f } $ms
  if ($null -eq $t) { return $null }
  Start-Sleep -Milliseconds 30
  [int64](Get-Content $f)
}
function Settle($s) { $null = $s.Proc.WaitForExit(15000) }

try {
  if (-not $CpuOnly) {
  # --- the watcher against a real second process, streams counted by state -------------------
  $m = Launch 'state:powershell.exe' 'a'
  Check 'plays by itself while nothing else makes sound (its own sound is not "another app")' (Holds { Playing $m } 5000)

  $s = PlayOther $zero8
  $t0 = StampOf $s 'start' 15000
  $tp = WaitFor { Paused $m } 6000
  Check 'another app starts sound: paused within 3 s of it' ($null -ne $tp -and $null -ne $t0 -and ($tp - $t0) -le 3000) (Sec $(if ($tp -and $t0) { $tp - $t0 }))
  $t1 = StampOf $s 'end' 15000
  $tr = WaitFor { -not (Paused $m) } 8000
  Check 'its sound is over: plays again 1 to 3.5 s later' ($null -ne $tr -and $null -ne $t1 -and ($tr - $t1) -ge 1000 -and ($tr - $t1) -le 3500) (Sec $(if ($tr -and $t1) { $tr - $t1 }))
  Settle $s

  $s = PlayOther $zeroBlip
  Check 'a 0.5 s blip pauses nothing' (Holds { Playing $m } 5000)
  Settle $s

  $s = PlayOther $zero8
  $null = WaitFor { Paused $m } 6000
  $null = Send $m 'action playback.seek_forward_short'
  $null = StampOf $s 'end' 15000
  Check 'a seek by the person cancels the resume' (Holds { Paused $m } 5000)
  Settle $s
  $null = Send $m 'action playback.play_pause'
  $null = WaitFor { Playing $m } 3000

  $s = PlayOther $zero8
  $null = WaitFor { Paused $m } 6000
  $null = Send $m 'action playback.play_pause'
  Check 'playing again by hand while the other sound goes on is not fought' (Holds { Playing $m } 4000)
  $null = StampOf $s 'end' 15000
  Check '... and nothing happens when that sound ends' (Holds { Playing $m } 4000)
  Settle $s

  $null = Send $m 'action playback.play_pause'
  $s = PlayOther $zero8
  $null = StampOf $s 'end' 15000
  Check 'what the person paused is neither paused again nor resumed' (Holds { Paused $m } 4000)
  Settle $s
  $null = Send $m 'action playback.play_pause'
  $null = WaitFor { Playing $m } 3000

  $s = PlayOther $zero8
  $null = WaitFor { Paused $m } 6000
  $null = Send $m 'action playback.stop'
  $null = StampOf $s 'end' 15000
  Check 'a stop by the person cancels the resume' (Holds { Paused $m } 5000)
  Settle $s
  $null = Send $m 'action playback.play_pause'
  $null = WaitFor { Playing $m } 3000

  $s = PlayOther $zero8
  $null = WaitFor { Paused $m } 6000
  $null = Send $m "open $clip"
  $null = WaitFor { Playing $m } 8000
  Check 'opening a file by hand while the other sound goes on is not fought' (Holds { Playing $m } 3000)
  $null = StampOf $s 'end' 15000
  Check '... and nothing happens when that sound ends' (Holds { Playing $m } 4000)
  Settle $s

  $null = Send $m 'set playback.pauseOnAudioFocus false'
  $s = PlayOther $zero8
  $null = StampOf $s 'start' 15000
  Check 'with the setting off nothing happens' (Holds { Playing $m } 5000)
  Settle $s
  $null = Send $m 'set playback.pauseOnAudioFocus true'
  $s = PlayOther $zero8
  $null = StampOf $s 'start' 15000
  Check 'turning the setting on in Settings takes effect at once' ($null -ne (WaitFor { Paused $m } 6000))
  $null = StampOf $s 'end' 15000
  Check '... and it resumes' ($null -ne (WaitFor { Playing $m } 8000))
  Settle $s
  Stop-Process -Id $m -Force -ErrorAction SilentlyContinue

  # --- the meter: silence and a very quiet tone do not count, a tone above -54 dBFS does ------
  $m = Launch 'meter' 'b'
  $s = PlayOther $zero8
  $null = StampOf $s 'start' 15000
  Check 'a silent stream does not count (meter)' (Holds { Playing $m } 5000)
  Settle $s
  $s = PlayOther $tone60
  $null = StampOf $s 'start' 15000
  Check 'a tone at -60 dBFS is below the threshold' (Holds { Playing $m } 4000)
  Settle $s
  $s = PlayOther $tone50
  $t0 = StampOf $s 'start' 15000
  $tp = WaitFor { Paused $m } 6000
  Check 'a tone at -50 dBFS counts: paused within 3 s' ($null -ne $tp -and $null -ne $t0 -and ($tp - $t0) -le 3000) (Sec $(if ($tp -and $t0) { $tp - $t0 }))
  $null = StampOf $s 'end' 15000
  Check '... and plays again when it is over' ($null -ne (WaitFor { Playing $m } 8000))
  Settle $s
  Stop-Process -Id $m -Force -ErrorAction SilentlyContinue

  }

  # --- what the watcher costs ------------------------------------------------------------------
  if ($Cpu -or $CpuOnly) {
    $m = Launch 'meter' 'c' '{"playback.pauseOnAudioFocus":false}'
    Start-Sleep -Seconds 3
    $proc = [Diagnostics.Process]::GetProcessById($m)
    $before = @($proc.Threads | ForEach-Object { $_.Id })
    $null = Send $m 'set playback.pauseOnAudioFocus true'
    Start-Sleep -Seconds 3
    $proc.Refresh()
    $ids = @($proc.Threads | ForEach-Object { $_.Id } | Where-Object { $_ -notin $before })
    function Measure-Cost([int]$sec) {
      $proc.Refresh()
      $t0 = @($proc.Threads | Where-Object { $_.Id -in $ids } | ForEach-Object { $_.TotalProcessorTime.TotalMilliseconds })
      $p0 = $proc.TotalProcessorTime.TotalMilliseconds
      Start-Sleep -Seconds $sec
      $proc.Refresh()
      $t1 = @($proc.Threads | Where-Object { $_.Id -in $ids } | ForEach-Object { $_.TotalProcessorTime.TotalMilliseconds })
      '{0:N2} % of one core for the new threads ({1}), {2:N2} % for the whole process' -f `
        ((($t1 | Measure-Object -Sum).Sum - ($t0 | Measure-Object -Sum).Sum) / ($sec * 10)), $ids.Count, (($proc.TotalProcessorTime.TotalMilliseconds - $p0) / ($sec * 10))
    }
    "CPU, setting on, the clip plays: $(Measure-Cost 20)"
    $null = Send $m 'action playback.play_pause'
    Start-Sleep -Seconds 3
    "CPU, setting on, paused by hand: $(Measure-Cost 20)"
    Stop-Process -Id $m -Force -ErrorAction SilentlyContinue
  }
} finally {
  foreach ($id in $started) { Stop-Process -Id $id -Force -ErrorAction SilentlyContinue }
}
"$failures failure(s)"
exit $failures
