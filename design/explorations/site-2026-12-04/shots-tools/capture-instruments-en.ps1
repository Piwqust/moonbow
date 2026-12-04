# Screenshots of the colorist tools, the audio meters and a torrent's page, over the media from
# make-instruments.mjs. Hidden --automation instances only (session.ps1): nothing shows on screen, no
# focus is taken and nothing is heard (while the meters listen, Moonbow plays volume 0 as digital
# silence). The torrent is invented and never played, and metadata lookup is off: nothing goes online.
#   powershell -File site\tools\shots\capture-instruments.ps1 [-Only scopes,grade,falsecolor,meters,torrent]
param([string]$Only = "", [string]$Language = "en", [string]$OutDir = "")
$OnlyList = @($Only -split "," | Where-Object { $_ })
. "$PSScriptRoot\session.ps1"
$ShotsOut = Join-Path $PSScriptRoot "..\raycast\shots-raw-en"
$script:Lang = $Language
if ($OutDir) { $ShotsOut = $OutDir }
$want = { param($n) $OnlyList.Count -eq 0 -or $OnlyList -contains $n }
$Inst = Join-Path $env:TEMP "moonbow-site2\Movies"
$film = Get-ChildItem $Inst -Filter *.mp4 | Select-Object -First 1 -ExpandProperty FullName
$track = Join-Path $Inst "Moonbow.flac"
$torrent = Get-ChildItem $Inst -Filter *.torrent | Select-Object -First 1 -ExpandProperty FullName
$ru = $Language -ne "en"

if ((& $want "scopes") -or (& $want "grade") -or (& $want "falsecolor")) {
  $id = New-Moonbow "colorist" @{ "colorist.enabled" = $true; "colorist.vectorZoom" = "2"; "colorist.showCie" = $true } -NoLibrary
  try {
    Idle $id 60000
    Cmd $id "open $film"; Idle $id; Start-Sleep -Milliseconds 1500
    Cmd $id "action playback.play_pause"; Idle $id; Start-Sleep -Milliseconds 9000  # the first-run hint fades out
    Set-Pointer $id 1300 500
    if (& $want "falsecolor") {
      Cmd $id "colorist view falsecolor"; Idle $id; Start-Sleep -Milliseconds 1500
      Shot $id "falsecolor"
      Cmd $id "colorist view none"; Idle $id; Start-Sleep -Milliseconds 600
    }
    if (& $want "scopes") {
      Cmd $id "window open scopes"; Idle $id; Start-Sleep -Milliseconds 3500
      Shot $id "scopes" $(if ($ru) { "Видеоскопы" } else { "Video scopes" })
      Cmd $id "window close scopes"; Idle $id
    }
    if (& $want "grade") {
      # A warm look on the grade, so the wheels show something.
      Cmd $id "set colorist.gradeLift `"0,0.008,0.015,0`""
      Cmd $id "set colorist.gradeGamma `"0.01,0,-0.01,0`""
      Cmd $id "set colorist.gradeGain `"0.025,0.01,-0.02,0`""
      Cmd $id "set colorist.gradeContrast 1.08"
      Cmd $id "set colorist.gradeSaturation 0.94"
      Cmd $id "set colorist.gradeTemperature 14"
      Cmd $id "set colorist.gradeCurveY `"0,0.02;0.25,0.23;0.75,0.77;1,0.97`""
      Cmd $id "action colorist.grade"; Idle $id; Start-Sleep -Milliseconds 2500
      Shot $id "grade" $(if ($ru) { "Цветокоррекция" } else { "Color grading" })
    }
  } finally { Stop-Moonbow $id }
}

if (& $want "meters") {
  $id = New-Moonbow "meters" @{ "audio.vuReference" = "-10" } -NoLibrary
  try {
    Idle $id 60000
    Cmd $id "open $track"; Idle $id; Start-Sleep -Milliseconds 800
    Cmd $id "action app.audio_meters"; Start-Sleep -Milliseconds 15000
    Shot $id "meters" $(if ($ru) { "Индикаторы" } else { "Audio meters" })
  } finally { Stop-Moonbow $id }
}

if (& $want "torrent") {
  $id = New-Moonbow "torrent" @{ "privacy.fetchMetadata" = $false } -NoLibrary
  try {
    Idle $id 60000
    Cmd $id "drop $torrent"; Idle $id; Start-Sleep -Milliseconds 2500
    Shot $id "torrent"
  } finally { Stop-Moonbow $id }
}
