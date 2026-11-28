# Downloads a libmpv dev build (shinchiro/mpv-winbuild-cmake) into third_party/mpv. libmpv-2.dll ships
# in the signed update, so its SHA-256 must match the pinned one (or -Sha256) before it is installed.
# Usage: powershell -ExecutionPolicy Bypass -File tools\fetch-libmpv.ps1 [-Tag 20261017] [-Sha256 <hash>]
param(
    [string]$Tag = "latest",
    [string]$Sha256 = ""  # of libmpv-2.dll, for a tag not pinned below
)
$ErrorActionPreference = "Stop"

# libmpv-2.dll of each release tag in use (THIRD_PARTY_NOTICES.md).
$pinned = @{ "20261017" = "3c7dedc13718d9c3f38d41f9f2a1aed01810850982020f34f03b67a13b0659e8" }

$root = Split-Path -Parent $PSScriptRoot
$dest = Join-Path $root "third_party\mpv"
$api  = if ($Tag -eq "latest") {
    "https://api.github.com/repos/shinchiro/mpv-winbuild-cmake/releases/latest"
} else {
    "https://api.github.com/repos/shinchiro/mpv-winbuild-cmake/releases/tags/$Tag"
}

$release = Invoke-RestMethod $api
$asset = $release.assets | Where-Object { $_.name -like "mpv-dev-x86_64-2*.7z" } | Select-Object -First 1
if (-not $asset) { throw "No mpv-dev-x86_64 asset in release $($release.tag_name)" }

$work = Join-Path $root "third_party\_download"
if (Test-Path $work) { Remove-Item -Recurse -Force $work }
New-Item -ItemType Directory -Force $work | Out-Null
$archive = Join-Path $work $asset.name

Write-Host "Downloading $($asset.name) ($([math]::Round($asset.size / 1MB, 1)) MB)"
Invoke-WebRequest $asset.browser_download_url -OutFile $archive

$extract = Join-Path $work "x"
New-Item -ItemType Directory -Force $extract | Out-Null
# 7-Zip if it is there (CI runners have it); else Windows' own bsdtar, which reads this .7z on
# Windows 10 and 11 but not on Windows Server 2022 (no LZMA there). Never a GNU tar from PATH.
$sevenZip = @((Get-Command 7z -ErrorAction SilentlyContinue).Source, (Join-Path $env:ProgramFiles "7-Zip\7z.exe")) |
    Where-Object { $_ -and (Test-Path $_) } | Select-Object -First 1
if ($sevenZip) {
    & $sevenZip x $archive "-o$extract" -y | Out-Null
} else {
    $tar = Join-Path $env:SystemRoot "System32\tar.exe"
    if (-not (Test-Path $tar)) { $tar = "tar" }
    & $tar -xf $archive -C $extract
}
if ($LASTEXITCODE -ne 0) { throw "could not extract $archive" }

# Checked before anything is replaced: a failed check leaves the libmpv already there.
$dll = Join-Path $extract "libmpv-2.dll"
if (-not (Test-Path $dll)) { throw "$($asset.name) has no libmpv-2.dll" }
$got = (Get-FileHash -Algorithm SHA256 $dll).Hash.ToLower()
$want = if ($Sha256) { $Sha256 } else { $pinned[[string]$release.tag_name] }
if (-not $want) {
    throw ("libmpv-2.dll of tag $($release.tag_name) is not pinned. Its SHA-256 is $got. If that is the " +
           "build you mean, run again with -Tag $($release.tag_name) -Sha256 $got, or add it to the list.")
}
if ($got -ne $want) { throw "libmpv-2.dll of $($asset.name): SHA-256 is $got, expected $want" }

if (Test-Path $dest) { Remove-Item -Recurse -Force $dest }
New-Item -ItemType Directory -Force $dest | Out-Null
Copy-Item -Recurse (Join-Path $extract "include") $dest
Get-ChildItem $extract -Filter "libmpv*.dll" | Copy-Item -Destination $dest
Set-Content -Path (Join-Path $dest "VERSION.txt") -Value $asset.name

Remove-Item -Recurse -Force $work
Write-Host "libmpv ready in $dest"
Get-ChildItem $dest -Recurse | Select-Object -ExpandProperty FullName
