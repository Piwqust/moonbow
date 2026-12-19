# The library home in every built-in look, each with the same watch history, so the cards match across shots.
# Hidden --automation instances only (session.ps1). Writes home-<look>.png to shots-raw (or shots-raw-en).
param([string]$Language = "ru")
$Lang = $Language
. "$PSScriptRoot\session.ps1"
$looks = [ordered]@{
  "dark"     = @{ "general.theme" = "dark";  "interface.skin" = "moonbow" }
  "light"    = @{ "general.theme" = "light"; "interface.skin" = "moonbow" }
  "oled"     = @{ "general.theme" = "dark";  "interface.skin" = "oled" }
  "contrast" = @{ "general.theme" = "dark";  "interface.skin" = "contrast" }
  "sepia"    = @{ "general.theme" = "light"; "interface.skin" = "sepia" }
}
foreach ($name in $looks.Keys) {
  $id = New-Moonbow "look-$name" $looks[$name]
  try {
    Idle $id 90000
    Watch $id
    Cmd $id "nav home"; Idle $id; Start-Sleep -Milliseconds 1000
    Shot $id "home-$name"
  } finally { Stop-Moonbow $id }
}
