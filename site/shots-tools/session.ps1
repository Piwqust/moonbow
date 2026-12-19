# Shared helpers for the site's screenshot scripts. Dot-source it: . "$PSScriptRoot\session.ps1"
# Every Moonbow here is a hidden --automation test instance (no window on screen, no focus taken),
# driven by the repo's own tools in tools\dev. Only processes started here are stopped.
# $Lang ("ru" or "en") is set by the script that dot-sources it; make-media.mjs wrote that language's shots-<lang>.json.
$Repo = (Resolve-Path "$PSScriptRoot\..\..").Path
$Dev = Join-Path $Repo "tools\dev"
$Exe = "$Repo\build\Moonbow.exe", "$Repo\dist\build\Moonbow.exe" | Where-Object { Test-Path $_ } |
  Sort-Object { (Get-Item $_).LastWriteTime } | Select-Object -Last 1
$Enc = New-Object System.Text.UTF8Encoding $false
$Demo = [IO.File]::ReadAllText((Join-Path $env:TEMP "moonbow-site2\shots-$Lang.json"), $Enc) | ConvertFrom-Json
$Media = $Demo.media
$ShotsOut = Join-Path $PSScriptRoot $(if ($Lang -eq "en") { "..\shots-raw-en" } else { "..\shots-raw" })

# A fresh data folder with the window placed at an exact size (client 1280x800 DIP at 2x = 2560x1600 px
# plus the frame) and the onboarding skipped. -Settings is merged into settings.json.
function New-Moonbow([string]$Name, [hashtable]$Settings = @{}, [string[]]$Files = @(), [switch]$NoLibrary) {
  $data = Join-Path $env:TEMP "moonbow-site2\data-$Lang-$Name"
  if (Test-Path $data) { Remove-Item -Recurse -Force $data }
  New-Item -ItemType Directory -Force $data | Out-Null
  [IO.File]::WriteAllText("$data\ui.json", '{"onboarded":"1","window.placement":"100,60,2660,1700,0"}', $Enc)
  $s = @{ "general.language" = $Lang; "general.theme" = "dark" }
  foreach ($k in $Settings.Keys) { $s[$k] = $Settings[$k] }
  $json = ($s | ConvertTo-Json -Compress)
  $a = @{ DataDir = $data; Exe = $Exe; Settings = $json; Scale = 1.6 }
  if (-not $NoLibrary) { $a.Library = $Media }
  $id = & "$Dev\launch.ps1" @a @Files
  Start-Sleep -Milliseconds 1500
  return [int]$id
}
function Cmd([int]$Id, [string]$Command, [int]$TimeoutMs = 20000) {
  $r = & "$Dev\command.ps1" -ProcessId $Id -Command $Command -TimeoutMs $TimeoutMs
  if (($r | Select-Object -First 1) -ne "ok") { Write-Warning "$Command -> $($r -join ' ')" }
}
function Idle([int]$Id, [int]$TimeoutMs = 30000) { & "$Dev\command.ps1" -ProcessId $Id -Command "wait-idle" -TimeoutMs $TimeoutMs -Quiet | Out-Null }
function Shot([int]$Id, [string]$Name, [string]$Title = "") {
  New-Item -ItemType Directory -Force $ShotsOut | Out-Null
  $out = Join-Path (Resolve-Path $ShotsOut) "$Name.png"
  $a = @{ ProcessId = $Id; Out = $out }
  if ($Title) { $a.Title = $Title }
  $size = & "$Dev\capture.ps1" @a
  "$Name  $size"
}
# Opens every file of shots.json where its watching stopped, so the home page and the series have their progress.
function Watch([int]$Id) {
  foreach ($h in $Demo.history) {
    Cmd $Id "open $($h.file)"; Idle $Id; Start-Sleep -Milliseconds 900
    Cmd $Id "action playback.jump_$([math]::Min(90, $h.percent))"; Idle $Id
    if ($h.percent -gt 90) { 1..3 | ForEach-Object { Cmd $Id "action playback.seek_forward_long"; Idle $Id } }  # watched: past 95 %
    Start-Sleep -Milliseconds 900
  }
  Cmd $Id "action media.close"; Idle $Id
}
function Title([string]$Ru, [string]$En) { if ($Lang -eq "en") { $En } else { $Ru } }
function Key([int]$Id, [string]$Key, [switch]$Ctrl, [switch]$Shift) {
  $a = @{ ProcessId = $Id; Key = $Key }
  if ($Ctrl) { $a.Ctrl = $true }
  if ($Shift) { $a.Shift = $true }
  & "$Dev\input.ps1" @a | Out-Null
}
function Set-Pointer([int]$Id, [int]$X, [int]$Y) { & "$Dev\input.ps1" -ProcessId $Id -Move "$X,$Y" | Out-Null }
function Stop-Moonbow([int]$Id) { Stop-Process -Id $Id -Force -ErrorAction SilentlyContinue }

