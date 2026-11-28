# Proves the interface stops drawing when nothing moves: hidden test instances with MOONBOW_TRACE=1
# count the frames of all their windows on each screen. Prints a table; exit code 1 when a screen
# draws more often than its limit (about 0/s when idle, about 60/s while a fill or visualizer moves).
# Usage: tools\dev\idle-frames.ps1 [-Exe path] [-Seconds 3] [-Only video|karaoke|spectrum|library]
# Needs ffmpeg on PATH (it makes its own test media in -Work). Nothing shows, nothing is heard.
param([string]$Exe = "", [double]$Seconds = 3, [string]$Only = "", [string]$Work = "")
$ErrorActionPreference = "Stop"
if (-not $Exe) { $Exe = Join-Path $PSScriptRoot "..\..\build\Moonbow.exe" }
$Exe = (Resolve-Path $Exe).Path
if (-not $Work) { $Work = Join-Path $env:TEMP "moonbow-idle-frames" }
Add-Type @"
using System; using System.Text; using System.Runtime.InteropServices;
public static class MoonbowIdle {
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc p, IntPtr l);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll")] public static extern IntPtr GetWindow(IntPtr h, uint cmd);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassName(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll", EntryPoint="PostMessageW")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  public static IntPtr FindMain(uint pid) {
    IntPtr found = IntPtr.Zero;
    EnumWindows((h, l) => { uint p; GetWindowThreadProcessId(h, out p);
      var c = new StringBuilder(64); GetClassName(h, c, 64);
      if (p == pid && c.ToString() == "MoonbowHost" && GetWindow(h, 4) == IntPtr.Zero) { found = h; return false; }
      return true; }, IntPtr.Zero);
    return found;
  }
}
"@

# Test media, made once: a video with chapters and subtitles, a song with a word-timed .lrc over one
# 40 s line, a second song without lyrics (the visualizer), a saturated cover.
$media = Join-Path $Work "media"
$videoDir = Join-Path $media "Videos"
$musicDir = Join-Path $media "Music\Idle Artist\Idle Album"
$video = Join-Path $videoDir "idle video.mkv"
$song = Join-Path $musicDir "01 idle karaoke.mp3"
$plain = Join-Path $musicDir "02 idle spectrum.mp3"
New-Item -ItemType Directory -Force $videoDir, $musicDir, (Join-Path $Work "tmp") | Out-Null
$utf8 = New-Object System.Text.UTF8Encoding $false
# An array: PowerShell would read "-c:v" in a function's own arguments as "-c:" and "v".
function Invoke-Ffmpeg([string[]]$a) { & ffmpeg -hide_banner -loglevel error -y @a; if ($LASTEXITCODE) { throw "ffmpeg failed: $a" } }
if (-not (Test-Path $video)) {
    $chapters = Join-Path $Work "chapters.txt"
    $meta = ";FFMETADATA1`n" + (((0..3) | ForEach-Object {
                "[CHAPTER]`nTIMEBASE=1/1000`nSTART=$($_ * 30000)`nEND=$(($_ + 1) * 30000)`ntitle=Chapter $($_ + 1)" }) -join "`n")
    [IO.File]::WriteAllText($chapters, $meta + "`n", $utf8)
    Invoke-Ffmpeg @("-f", "lavfi", "-i", "testsrc2=size=1280x720:rate=30:duration=120",
        "-f", "lavfi", "-i", "sine=frequency=330:duration=120", "-i", $chapters, "-map_metadata", "2", "-map", "0:v",
        "-map", "1:a", "-c:v", "libx264", "-preset", "ultrafast", "-pix_fmt", "yuv420p", "-c:a", "aac", $video)
    [IO.File]::WriteAllText([IO.Path]::ChangeExtension($video, ".srt"), "1`n00:00:00,000 --> 00:02:00,000`nidle`n", $utf8)
}
$n = 0
foreach ($s in @($song, $plain)) {
    $n++
    if (Test-Path $s) { continue }
    $tone = "aevalsrc=0.25*sin(2*PI*220*t)+0.2*sin(2*PI*1760*t)*abs(sin(2*PI*0.7*t))+0.15*(random(0)-0.5):d=90:s=44100"
    Invoke-Ffmpeg @("-f", "lavfi", "-i", $tone, "-c:a", "libmp3lame", "-metadata", "artist=Idle Artist",
        "-metadata", "album=Idle Album", "-metadata", "title=Idle Song $n", "-metadata", "track=$n", $s)
}
[IO.File]::WriteAllText([IO.Path]::ChangeExtension($song, ".lrc"),
    "[00:00.00]<00:00.00>one <00:05.00>very <00:10.00>long <00:20.00>line<00:40.00>`n", $utf8)
$cover = Join-Path $musicDir "cover.jpg"
if (-not (Test-Path $cover)) { Invoke-Ffmpeg @("-f", "lavfi", "-i", "color=c=0x1E78E0:s=600x600", "-frames:v", "1", $cover) }

# The instances get a temp folder of their own: their trace file holds only their lines.
$saved = @{ TEMP = $env:TEMP; TMP = $env:TMP; MOONBOW_TRACE = $env:MOONBOW_TRACE }
$env:TEMP = $env:TMP = Join-Path $Work "tmp"
$env:MOONBOW_TRACE = "1"
$trace = Join-Path $env:TEMP "moonbow-trace.txt"

function Send-Command([int]$procId, [string]$command, [int]$timeoutMs = 10000) {
    $r = & (Join-Path $PSScriptRoot "command.ps1") -ProcessId $procId -Command $command -TimeoutMs $timeoutMs
    if ($LASTEXITCODE) { throw "'$command' failed: $r" }
    ($r | Select-Object -Skip 1) -join "`n"
}
# Waits for the app to settle; a screen that never does is measured anyway (and fails its row).
function Wait-Idle([int]$procId, [int]$timeoutMs = 4000) {
    & (Join-Path $PSScriptRoot "command.ps1") -ProcessId $procId -Command "wait-idle" -TimeoutMs $timeoutMs -Quiet
}
function Wait-State([int]$procId, [string]$line) {
    for ($i = 0; $i -lt 150; $i++) {
        if ((Send-Command $procId "state") -split "`n" -contains $line) { return }
        Start-Sleep -Milliseconds 100
    }
    throw "state never had $line"
}
function Start-Instance([string]$name, [string]$settings, [string[]]$files = @(), [string]$library = "") {
    Remove-Item $trace -ErrorAction SilentlyContinue
    $launch = @{ DataDir = (Join-Path $env:TEMP "data-$name"); Exe = $Exe; Fresh = $true; Settings = $settings }
    if ($library) { $launch.Library = $library }
    $procId = [int](& (Join-Path $PSScriptRoot "launch.ps1") @launch @files)
    $script:started += $procId
    for ($i = 0; $i -lt 100 -and [MoonbowIdle]::FindMain([uint32]$procId) -eq [IntPtr]::Zero; $i++) { Start-Sleep -Milliseconds 100 }
    $procId
}
function Stop-Instance([int]$procId) {
    $p = Get-Process -Id $procId -ErrorAction SilentlyContinue
    if (-not $p) { return }
    try { Send-Command $procId "action app.quit" 3000 | Out-Null } catch { }
    if (-not $p.WaitForExit(5000)) { Stop-Process -Id $procId -Force }
}

# The once-a-second "<ms> <MB> frames N ..." trace lines (Host::Render, FrameStats): time and count.
function Get-FrameLines {
    for ($i = 0; $i -lt 20; $i++) {
        try {
            if (-not (Test-Path $trace)) { return @() }
            $fs = [IO.File]::Open($trace, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::ReadWrite)
            try { $text = (New-Object IO.StreamReader $fs).ReadToEnd() } finally { $fs.Dispose() }
            return @([regex]::Matches($text, '(?m)^\s*([\d.]+)\s+[\d.]+\s+frames (\d+)\s') | ForEach-Object {
                    [pscustomobject]@{ Ms = [double]::Parse($_.Groups[1].Value, [Globalization.CultureInfo]::InvariantCulture)
                        Frames = [int]$_.Groups[2].Value } })
        } catch [IO.IOException] { Start-Sleep -Milliseconds 20 }
    }
    throw "can't read $trace"
}
# A line is written by the first frame a second after the previous line, so a few frames would stay
# uncounted: repaints are posted (WM_APP+44) until a line is written, and they are subtracted.
function Sync-Frames([int]$procId) {
    $window = [MoonbowIdle]::FindMain([uint32]$procId)
    $before = @(Get-FrameLines).Count
    for ($posted = 1; $posted -le 5; $posted++) {
        [MoonbowIdle]::PostMessage($window, 0x802C, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
        Start-Sleep -Milliseconds 150
        $lines = @(Get-FrameLines)
        if ($lines.Count -gt $before) { return @{ posted = $posted; lines = $lines } }
        Start-Sleep -Milliseconds 950
    }
    throw "no frame statistics: is the window drawing at all?"
}
$rows = New-Object System.Collections.Generic.List[object]
function Measure-Screen([int]$procId, [string]$name, [double]$limit, [double]$settle = 1.5) {
    Wait-Idle $procId
    Start-Sleep -Milliseconds ([int]($settle * 1000))
    $first = Sync-Frames $procId
    $from = $first.lines.Count
    $p = Get-Process -Id $procId
    $cpu = $p.TotalProcessorTime.TotalSeconds
    $sw = [Diagnostics.Stopwatch]::StartNew()
    Start-Sleep -Milliseconds ([int]($Seconds * 1000))
    $p.Refresh()
    $busy = ($p.TotalProcessorTime.TotalSeconds - $cpu) / $sw.Elapsed.TotalSeconds * 100
    $last = Sync-Frames $procId
    $frames = -$last.posted
    for ($i = $from; $i -lt $last.lines.Count; $i++) { $frames += $last.lines[$i].Frames }
    # Between the two lines that start and end the count, by the app's own clock.
    $span = ($last.lines[$last.lines.Count - 1].Ms - $first.lines[$from - 1].Ms) / 1000
    $rate = [Math]::Max(0, $frames) / [Math]::Max(0.001, $span)
    $rows.Add([pscustomobject]@{ Screen = $name; "Frames/s" = [Math]::Round($rate, 1); Limit = $limit
            "CPU % of a core" = [Math]::Round($busy, 1); Result = $(if ($rate -le $limit) { "ok" } else { "FAIL" }) })
    Write-Host ("  {0}: {1:0.0} frames/s, {2:0.0} % CPU" -f $name, $rate, $busy)
}
# Idle: under one frame a second (a stray late image or tooltip). Moving: the fill or visualizer
# at about 60 a second, plus the control bar's clock.
$idle = 1.0; $moving = 70.0

$script:started = @()
try {
    Write-Host "Measuring $Exe"
    if (-not $Only -or $Only -eq "video") {
        $id = Start-Instance "video" '{}' @($video)
        Wait-State $id "file=1"
        Wait-Idle $id 10000
        Send-Command $id "action playback.play_pause" | Out-Null
        Wait-State $id "paused=1"
        Measure-Screen $id "video paused" $idle
        foreach ($panel in "tracks", "settings", "subtitles", "queue", "chapters", "bookmarks", "speed") {
            Send-Command $id "panel $panel" | Out-Null
            Measure-Screen $id "video paused, $panel panel" $idle
            Send-Command $id "panel close" | Out-Null
        }
        # Controls that hide over the picture: playback itself must not redraw them.
        Send-Command $id "set interface.autoHide always" | Out-Null
        Send-Command $id "action playback.play_pause" | Out-Null
        # A pointer move starts the hide timer, as a real one would; then the pointer leaves.
        & (Join-Path $PSScriptRoot "input.ps1") -ProcessId $id -Move "640,300"
        & (Join-Path $PSScriptRoot "input.ps1") -ProcessId $id -Leave
        Start-Sleep -Seconds 4
        $tree = (& (Join-Path $PSScriptRoot "dump-tree.ps1") -ProcessId $id) -join "`n"
        if ($tree -notmatch 'ControlBar \[[^\]]+\] hidden') { throw "the controls did not hide" }
        Measure-Screen $id "video playing, controls hidden" $idle 1
        Stop-Instance $id
    }
    if (-not $Only -or $Only -eq "karaoke") {
        $id = Start-Instance "karaoke" '{"audio.lyricsKaraoke":"on"}' @($song)
        Wait-State $id "file=1"
        Start-Sleep -Seconds 4  # into "very", mid-word
        Measure-Screen $id "music playing, karaoke fill" $moving 0
        Send-Command $id "action playback.play_pause" | Out-Null
        Wait-State $id "paused=1"
        Measure-Screen $id "music paused, karaoke fill" $idle
        Stop-Instance $id
    }
    if (-not $Only -or $Only -eq "spectrum") {
        $id = Start-Instance "spectrum" '{"audio.visualizer":"spectrum"}' @($plain)
        Wait-State $id "file=1"
        Start-Sleep -Seconds 3
        Measure-Screen $id "music playing, spectrum" $moving 0
        Send-Command $id "action playback.play_pause" | Out-Null
        Wait-State $id "paused=1"
        Measure-Screen $id "music paused, spectrum" $idle
        Stop-Instance $id
    }
    if (-not $Only -or $Only -eq "library") {
        $id = Start-Instance "library" '{}' @() $media
        Wait-Idle $id 30000
        foreach ($route in "home", "videos", "videos folders", "music songs", "music albums", "music artists", "network",
            "torrents", "playlists", "recent") {
            Send-Command $id "nav $route" | Out-Null
            Wait-Idle $id 15000
            Measure-Screen $id "library: $route" $idle
        }
        Stop-Instance $id
    }
} finally {
    foreach ($id in $script:started) { Stop-Instance $id }
    foreach ($k in $saved.Keys) { Set-Item -Path "env:$k" -Value $saved[$k] }
}
$rows | Format-Table -AutoSize | Out-String -Width 120 | Write-Host
$failed = @($rows | Where-Object { $_.Result -ne "ok" })
if ($failed.Count) { Write-Host "$($failed.Count) of $($rows.Count) screens draw too often."; exit 1 }
Write-Host "All $($rows.Count) screens within their limits."
exit 0
