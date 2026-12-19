# Screenshots for the site: real Moonbow windows (the newest build) over the demo library from make-media.mjs,
# 1280x800 at 200 %. Hidden --automation instances only: nothing shows on screen.
#   powershell -File site\shots-tools\capture.ps1 [-Language en] [-Only hero,series]
# Writes PNGs to site\shots-raw (or shots-raw-en). Look at every one before using it.
param([string]$Only = "", [string]$Language = "ru")
$Lang = $Language
. "$PSScriptRoot\session.ps1"
$OnlyList = @($Only -split "," | Where-Object { $_ })
$want = { param($n) $OnlyList.Count -eq 0 -or $OnlyList -contains $n }

$id = New-Moonbow "dark"
try {
  Idle $id 90000
  Watch $id
  if (& $want "library-home") { Cmd $id "nav home"; Idle $id; Start-Sleep -Milliseconds 800; Shot $id "library-home" }
  if (& $want "series") { Cmd $id "nav videos show:$($Demo.show)"; Idle $id; Start-Sleep -Milliseconds 800; Shot $id "series" }
  if (& $want "album") { Cmd $id "nav music album:$($Demo.album)"; Idle $id; Start-Sleep -Milliseconds 800; Shot $id "album" }

  # The player: the hero film at 30 %, paused, subtitles on.
  Cmd $id "open $($Demo.hero)"; Idle $id; Start-Sleep -Milliseconds 800
  Cmd $id "action playback.jump_30"; Idle $id
  Cmd $id "action playback.play_pause"; Idle $id; Start-Sleep -Milliseconds 700
  Set-Pointer $id 1300 700; Start-Sleep -Milliseconds 3000  # the time bubble of the jump fades out
  if (& $want "hero") { Shot $id "hero" }
  # Each player shot on its own scene of the film (make-media.mjs), so the site doesn't repeat one still.
  function Scene([string]$Jump) { Cmd $id "action playback.$Jump"; Idle $id; Set-Pointer $id 1300 700; Start-Sleep -Milliseconds 3000 }
  if (& $want "player-seek") { Scene "jump_10"; Set-Pointer $id 1500 1575; Start-Sleep -Milliseconds 300; Set-Pointer $id 1520 1575; Start-Sleep -Milliseconds 1200; Shot $id "player-seek" }
  if (& $want "player-stats") { Scene "jump_50"; Cmd $id "action video.statistics"
    # A while of playing: the bit rate is counted over it.
    Cmd $id "action playback.play_pause"; Start-Sleep -Milliseconds 14000; Cmd $id "action playback.play_pause"; Idle $id; Set-Pointer $id 1310 700; Start-Sleep -Milliseconds 900; Shot $id "player-stats"; Cmd $id "action video.statistics" }
  if (& $want "palette") { Scene "jump_70"; Cmd $id "action app.commands"; Start-Sleep -Milliseconds 700; Shot $id "palette"; Key $id "Escape"; Key $id "Escape"; Cmd $id "menu close"; Start-Sleep -Milliseconds 400 }
  if (& $want "subtitles") { Scene "jump_90"; Cmd $id "panel subtitles"; Idle $id; Start-Sleep -Milliseconds 700; Shot $id "subtitles"; Cmd $id "panel close" }

  # Music with synced lyrics.
  if (& $want "music-lyrics") {
    Cmd $id "open $($Demo.track)"; Idle $id; Start-Sleep -Milliseconds 1200
    Cmd $id "action playback.jump_30"; Idle $id; Start-Sleep -Milliseconds 3000
    Set-Pointer $id 1300 600; Start-Sleep -Milliseconds 400
    Shot $id "music-lyrics"
  }
  if (& $want "settings") { Cmd $id "nav settings subtitles"; Idle $id; Start-Sleep -Milliseconds 900; Shot $id "settings" (Title "Настройки" "Settings") }
} finally { Stop-Moonbow $id }
