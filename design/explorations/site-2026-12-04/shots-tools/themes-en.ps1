# The library home in every built-in look, each with the same watch history, so the cards match across shots.
# Hidden --automation instances only (session.ps1). Writes home-<look>.png to raycast\shots-raw.
. "$PSScriptRoot\session.ps1"
$Media = Join-Path $env:TEMP "moonbow-site2\media-en"
$ShotsOut = Join-Path $PSScriptRoot "..\raycast\shots-raw-en"
$script:Lang = "en"
$looks = [ordered]@{
  "dark"     = @{ "general.theme" = "dark";  "interface.skin" = "moonbow" }
  "light"    = @{ "general.theme" = "light"; "interface.skin" = "moonbow" }
  "oled"     = @{ "general.theme" = "dark";  "interface.skin" = "oled" }
  "contrast" = @{ "general.theme" = "dark";  "interface.skin" = "contrast" }
  "sepia"    = @{ "general.theme" = "light"; "interface.skin" = "sepia" }
}
$history = @(@("Videos\Movies\High Water (2022).mp4", "playback.jump_60"), @("Videos\Series\North Wind\North Wind S02E01.mp4", "playback.jump_40"),
             @("Videos\Series\House by the Sea\House by the Sea S01E04.mp4", "playback.jump_30"))
foreach ($name in $looks.Keys) {
  $id = New-Moonbow "look-$name" $looks[$name]
  try {
    Idle $id 90000
    foreach ($p in $history) { Cmd $id "open $(Join-Path $Media $p[0])"; Idle $id; Start-Sleep -Milliseconds 600; Cmd $id "action $($p[1])"; Idle $id; Start-Sleep -Milliseconds 700 }
    Cmd $id "action media.close"; Idle $id
    Cmd $id "nav home"; Idle $id; Start-Sleep -Milliseconds 1000
    Shot $id "home-$name"
  } finally { Stop-Moonbow $id }
}
