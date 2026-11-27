# Puts the torrent engine's sources into third_party: libtorrent (with tools/libtorrent-moonbow.patch)
# and the Boost headers it needs. build.bat compiles the library from them once per configuration.
# Both downloads are pinned by SHA-256.
# Usage: powershell -ExecutionPolicy Bypass -File tools\fetch-libtorrent.ps1
$ErrorActionPreference = "Stop"
$ProgressPreference = "SilentlyContinue"

$sources = @(
    @{ Name = "libtorrent-rasterbar-2.0.16.tar.gz"
       Url  = "https://github.com/arvidn/libtorrent/releases/download/v2.0.16/libtorrent-rasterbar-2.0.16.tar.gz"
       Sha  = "8463b8d786141c3923dbf54ab34e5c3312af9913b591239cb0e30f66ead34b9b" },
    @{ Name = "boost_1_92_0.7z"
       Url  = "https://archives.boost.io/release/1.92.0/source/boost_1_92_0.7z"
       Sha  = "57f2ded2390068a44d88748425067e01a8c285257a4d9611d04ade9d8ec68615" }
)

$root  = Split-Path -Parent $PSScriptRoot
$third = Join-Path $root "third_party"
$work  = Join-Path $third "_download\torrent"
$lt    = Join-Path $third "libtorrent"
$boost = Join-Path $third "boost"

# 7-Zip if it is there (CI runners have it); else Windows' own bsdtar, as in fetch-libmpv.ps1.
$sevenZip = @((Get-Command 7z -ErrorAction SilentlyContinue).Source, (Join-Path $env:ProgramFiles "7-Zip\7z.exe")) |
    Where-Object { $_ -and (Test-Path $_) } | Select-Object -First 1
$tar = Join-Path $env:SystemRoot "System32\tar.exe"

if (Test-Path $work) { Remove-Item -Recurse -Force $work }
New-Item -ItemType Directory -Force $work | Out-Null

foreach ($s in $sources) {
    $s.File = Join-Path $work $s.Name
    Write-Host "Downloading $($s.Name)"
    Invoke-WebRequest $s.Url -OutFile $s.File
    $sha = (Get-FileHash -Algorithm SHA256 $s.File).Hash.ToLower()
    if ($sha -ne $s.Sha) { throw "$($s.Name): SHA-256 is $sha, expected $($s.Sha)" }
}

$ltOut = Join-Path $work "lt"
$boostOut = Join-Path $work "boost"
New-Item -ItemType Directory -Force $ltOut, $boostOut | Out-Null
& $tar -xf $sources[0].File -C $ltOut
if ($LASTEXITCODE -ne 0) { throw "could not extract $($sources[0].Name)" }
# Headers only: the rest of Boost (docs, tests, library sources) is not needed. Both tools report an
# error for two oddly named entries outside boost\, so the result is checked instead of the exit code.
if ($sevenZip) {
    & $sevenZip x $sources[1].File "-o$boostOut" "boost_1_92_0\boost" "boost_1_92_0\LICENSE_1_0.txt" -y | Out-Null
} else {
    $ErrorActionPreference = "Continue"
    & $tar -xf $sources[1].File -C $boostOut "boost_1_92_0/boost" "boost_1_92_0/LICENSE_1_0.txt" 2>$null
    $ErrorActionPreference = "Stop"
}
$boostSrc = Join-Path $boostOut "boost_1_92_0"
foreach ($f in "boost\version.hpp", "boost\asio.hpp", "boost\multiprecision\cpp_int.hpp") {
    if (-not (Test-Path (Join-Path $boostSrc $f))) { throw "Boost did not extract: $f is missing" }
}

foreach ($d in $lt, $boost) {
    if (Test-Path $d) { Remove-Item -Recurse -Force $d }
    New-Item -ItemType Directory -Force $d | Out-Null
}
$ltSrc = Join-Path $ltOut "libtorrent-rasterbar-2.0.16"
foreach ($p in "src", "include", "deps", "LICENSE", "COPYING") {
    Copy-Item -Recurse (Join-Path $ltSrc $p) $lt
}
Move-Item (Join-Path $boostSrc "boost") (Join-Path $boost "boost")
Copy-Item (Join-Path $boostSrc "LICENSE_1_0.txt") $boost

# `git apply` works on plain folders too; --directory is relative to the repository root.
Push-Location $root
try {
    & git apply -p1 --directory=third_party/libtorrent --unsafe-paths --ignore-whitespace `
        (Join-Path $PSScriptRoot "libtorrent-moonbow.patch")
    if ($LASTEXITCODE -ne 0) { throw "tools\libtorrent-moonbow.patch did not apply" }
} finally { Pop-Location }
if (-not (Select-String -Quiet -Path (Join-Path $lt "src\torrent.cpp") -Pattern "torrent::evict_pieces")) {
    throw "the patch reported success but did not change the sources"
}

Remove-Item -Recurse -Force $work
Write-Host "libtorrent 2.0.16 and Boost 1.92.0 headers are in third_party. build.bat compiles them."
