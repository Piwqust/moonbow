# Screenshots of the colorist tools, the audio meters and a torrent's page, over the media from
# make-media.mjs. Hidden --automation instances only (session.ps1): nothing shows on screen, no
# focus is taken and nothing is heard (while the meters listen, Moonbow plays volume 0 as digital
# silence). The torrent is invented and never played, and metadata lookup is off: nothing goes online.
#   powershell -File site\shots-tools\capture-instruments.ps1 [-Language en] [-Only scopes,grade,falsecolor,meters,torrent]
param([string]$Only = "", [string]$Language = "ru")
$Lang = $Language
. "$PSScriptRoot\session.ps1"
$OnlyList = @($Only -split "," | Where-Object { $_ })
$want = { param($n) $OnlyList.Count -eq 0 -or $OnlyList -contains $n }

if ((& $want "scopes") -or (& $want "grade") -or (& $want "falsecolor")) {
  $id = New-Moonbow "colorist" @{ "colorist.enabled" = $true; "colorist.vectorZoom" = "2"; "colorist.showCie" = $true } -NoLibrary
  try {
    Idle $id 60000
    Cmd $id "open $($Demo.graded)"; Idle $id; Start-Sleep -Milliseconds 1500
    Cmd $id "action playback.play_pause"; Idle $id; Start-Sleep -Milliseconds 9000  # the first-run hint fades out
    Set-Pointer $id 1300 500
    if (& $want "falsecolor") {
      Cmd $id "colorist view falsecolor"; Idle $id; Start-Sleep -Milliseconds 1500
      Shot $id "falsecolor"
      Cmd $id "colorist view none"; Idle $id; Start-Sleep -Milliseconds 600
    }
    if (& $want "scopes") {
      Cmd $id "window open scopes"; Idle $id; Start-Sleep -Milliseconds 3500
      Shot $id "scopes" (Title "Видеоскопы" "Video scopes")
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
      Shot $id "grade" (Title "Цветокоррекция" "Color grading")
    }
  } finally { Stop-Moonbow $id }
}

if (& $want "meters") {
  $id = New-Moonbow "meters" @{ "audio.vuReference" = "-10" } -NoLibrary
  try {
    Idle $id 60000
    Cmd $id "open $($Demo.flac)"; Idle $id; Start-Sleep -Milliseconds 800
    Cmd $id "action playback.jump_20"; Idle $id  # into the chorus, so the needles and the loudness have a way to go
    Cmd $id "action app.audio_meters"; Start-Sleep -Milliseconds 18000
    Shot $id "meters" (Title "Индикаторы" "Audio meters")
  } finally { Stop-Moonbow $id }
}

if (& $want "torrent") {
  $id = New-Moonbow "torrent" @{ "privacy.fetchMetadata" = $false } -NoLibrary
  try {
    Idle $id 60000
    Cmd $id "drop $($Demo.torrent)"; Idle $id; Start-Sleep -Milliseconds 2500
    Shot $id "torrent"
  } finally { Stop-Moonbow $id }
}
