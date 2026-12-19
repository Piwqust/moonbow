# Puts the WebView2 SDK's header and static loader (the NuGet package Microsoft.Web.WebView2) into
# third_party\webview2. Animated SVG is drawn by Windows' own WebView2 (src\anim\WebFrames.cpp).
# Usage: powershell -ExecutionPolicy Bypass -File tools\fetch-webview2.ps1 [-Package <a .nupkg on disk>]
param([string]$Package = "")
$ErrorActionPreference = "Stop"

$version = "1.0.4314.35"
$sha256 = "90778deb1b77e36292828b4b5833c9255c27533f40e0ddd55891ae718944edc4"

$root = Split-Path -Parent $PSScriptRoot
$dest = Join-Path $root "third_party\webview2"
$work = Join-Path $root "third_party\_download\webview2"
if (Test-Path $work) { Remove-Item -Recurse -Force $work }
New-Item -ItemType Directory -Force $work | Out-Null

$zip = Join-Path $work "webview2.zip"
if ($Package) {
    Copy-Item $Package $zip
} else {
    $ProgressPreference = "SilentlyContinue"
    Write-Host "Downloading Microsoft.Web.WebView2 $version"
    Invoke-WebRequest "https://api.nuget.org/v3-flatcontainer/microsoft.web.webview2/$version/microsoft.web.webview2.$version.nupkg" -OutFile $zip
}
$got = (Get-FileHash -Algorithm SHA256 $zip).Hash.ToLower()
if ($got -ne $sha256) { throw "Microsoft.Web.WebView2 ${version}: SHA-256 is $got, expected $sha256" }

Expand-Archive $zip (Join-Path $work "x")
if (Test-Path $dest) { Remove-Item -Recurse -Force $dest }
New-Item -ItemType Directory -Force (Join-Path $dest "include") | Out-Null
$native = Join-Path $work "x\build\native"
Copy-Item (Join-Path $native "include\WebView2.h") (Join-Path $dest "include")
Copy-Item (Join-Path $native "include\WebView2EnvironmentOptions.h") (Join-Path $dest "include")
Copy-Item (Join-Path $native "x64\WebView2LoaderStatic.lib") $dest
Copy-Item (Join-Path $work "x\LICENSE.txt") $dest
Set-Content -Path (Join-Path $dest "VERSION.txt") -Value $version
Remove-Item -Recurse -Force $work
Write-Host "WebView2 SDK $version ready in $dest"
