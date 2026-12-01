<p align="center">
  <img src="docs/images/en/banner.png" width="900" alt="Moonbow: starts as a quiet player, opens into a studio. Native Windows media player with colorist scopes, VU meters, and RAM torrent streaming.">
</p>

<h1 align="center">Moonbow</h1>

<p align="center">
  <b>Starts as a quiet player. Opens into a studio.</b><br>
  A native C++20 &amp; Direct2D media player for Windows 10 and 11 with built-in colorist scopes, calibrated VU &amp; EBU&nbsp;R128 meters, RAM-only torrent streaming, and a smart library.
</p>

<p align="center">
  <a href="https://github.com/Piwqust/moonbow/releases/latest/download/Moonbow-windows-x64-setup.exe"><img src="https://img.shields.io/badge/Download-Windows%20x64-E6B86A?style=for-the-badge&logo=windows&logoColor=07080A" alt="Download for Windows x64"></a>
</p>
<p align="center">
  <img src="https://img.shields.io/badge/Windows-10%20%7C%2011%20x64-15181F" alt="Windows 10 and 11 x64">
  <a href="LICENSE"><img src="https://img.shields.io/badge/License-GPL--3.0-15181F" alt="License: GPL-3.0"></a>
  <img src="https://img.shields.io/badge/Engine-C%2B%2B20%20%C2%B7%20Direct2D%20%C2%B7%20libmpv-15181F" alt="Native C++20, Direct2D, libmpv">
</p>

<p align="center">
  <a href="#install">Install</a> ·
  <a href="#studio-underneath">Inside Moonbow</a> ·
  <a href="#speed">Speed</a> ·
  <a href="#everything-included">Features</a> ·
  <a href="#keyboard-shortcuts">Shortcuts</a> ·
  <a href="#build-from-source">Build</a> ·
  <a href="https://moonbow.angleford.co/en/">Website</a> ·
  <b>English</b> ·
  <a href="README.ru.md">Русский</a>
</p>

---

## Why Moonbow exists

On Windows you used to pick one: a player stuck in a 2005 interface that handles everything, a clean modern shell that stops at play/pause, or bloated adware.

Moonbow is an attempt to remove the ceiling without cluttering the room:

| Quiet on double-click | Uncompromising studio inside | Zero-compromise native speed |
|---|---|---|
| Monochrome UI so only your film brings color to the screen. **40** everyday settings by default, **0** accounts, **0** telemetry. | Toggle **Colorist mode** (`Ctrl+Shift+W`), **Audio meters** (`Ctrl+Shift+M`), or drop a **magnet link** to stream in RAM. | Window appears in **0.07 s**, first 1080p frame in **0.42 s**, **0% CPU** while paused. Written directly in C++20, Win32, and Direct2D. |

> [!NOTE]
> Tagged release **0.4.0** ships the smart library, season tracking, audio intro skip, word-synced lyrics, DVD/Blu-ray ISO menus, and detachable windows. Colorist tools, expanded EBU R128 meters, RAM-only torrents, LAN QR remote, and JSON IPC are complete on `main` for **0.5.0**. See [`CHANGELOG.md`](CHANGELOG.md).

---

## Studio underneath

<table>
  <tr>
    <td width="50%" valign="top">
      <img src="docs/images/shots/player-seek.jpg" alt="Playback window with hover frame preview over the seek bar">
      <h3>Cinema &amp; zero-copy GPU</h3>
      Instant seekbar frame previews, chapters, A-B loop, audio-fingerprint intro skip, NVIDIA RTX / Intel AI upscaling, RTX Video HDR, custom <code>.glsl</code> shaders, 4×4 PNG contact sheets, and lossless A-B clip export.
    </td>
    <td width="50%" valign="top">
      <img src="docs/images/shots/scopes.png" alt="Colorist video scopes: waveform, RGB parade, vectorscope, CIE 1931, histogram">
      <h3>Colorist video scopes</h3>
      16-bit paused analysis without scaling blur: luma/RGB waveform, RGB &amp; YCbCr parade, vectorscope with skin-tone line, CIE 1931 gamut, false color, zebras, clipping, and frame guides.
    </td>
  </tr>
  <tr>
    <td valign="top">
      <img src="docs/images/shots/grade.png" alt="Color grading suite with 4 color wheels and RGB curves">
      <h3>Color grading &amp; .cube LUTs</h3>
      Four color wheels (lift, gamma, gain, offset), contrast/pivot, temp/tint, custom RGB curves, white balance eyedropper, live before/after wipe, input LUTs, and 33-point <code>.cube</code> export.
    </td>
    <td valign="top">
      <img src="docs/images/shots/meters.png" alt="Audio metering rack: twin analog VU needles, EBU R128 loudness, goniometer, spectrum">
      <h3>VU &amp; EBU R128 metering rack</h3>
      Pre-fader K-weighted EBU R128 loudness (<code>I</code>, <code>M</code>, <code>S</code>, <code>LRA</code>), calibrated analog VU needles, stereo phase goniometer, correlation, balance, and 56-band peak-drop spectrum.
    </td>
  </tr>
  <tr>
    <td valign="top">
      <img src="docs/images/shots/music-lyrics.jpg" alt="Music view with album art and word-synced lyrics">
      <h3>Music &amp; audiophile playback</h3>
      Word-by-word <code>.lrc</code> / LRCLIB lyrics, non-destructive EBU R128 loudness normalization, Dialogue boost, WASAPI Exclusive, TrueHD/DTS-HD passthrough, gapless crossfade (1–12 s), and fast native tag parsing.
    </td>
    <td valign="top">
      <img src="docs/images/shots/torrent.png" alt="Torrent season view with episodes buffered in RAM">
      <h3>RAM-only torrent streaming</h3>
      Drop a <code>.torrent</code> or magnet link and watch immediately. Playback stays in a configurable RAM ring buffer (512 MB default) with zero SSD writes, episode grouping, internal subtitles, and SOCKS5 proxy.
    </td>
  </tr>
  <tr>
    <td valign="top">
      <img src="docs/images/shots/library-home.jpg" alt="Smart library home screen with Continue Watching">
      <h3>Smart library &amp; Smart Views</h3>
      Continue Watching with remaining time, season grouping (including anime numbering), live folder watcher, and Smart Views filtering. Never moves or renames your files.
    </td>
    <td valign="top">
      <img src="docs/images/shots/palette.jpg" alt="Ctrl+K command palette over playback">
      <h3>Ctrl+K, detached windows &amp; LAN remote</h3>
      92 commands via <code>Ctrl+K</code>, pop any panel out onto a second monitor, automate via Named Pipe JSON IPC, or control playback from your phone with the built-in QR &amp; PIN web remote.
    </td>
  </tr>
</table>

---

## Speed

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/images/benchmark-dark.svg">
    <img src="docs/images/benchmark-light.svg" width="880" alt="Timecode finish ruler: Moonbow 0.07s window / 0.42s first frame vs VLC 3.0.24 and MPC-HC 2.8.5">
  </picture>
</p>

Measured externally by watching each player's window on the same machine (Intel Core i9-14900K, RTX 4080, Windows 11, 4K 240 Hz, medians; scripts and raw data in [`qa/perf/compare`](qa/perf/compare)):

| Metric | Moonbow 0.2.0 | VLC 3.0.24 | MPC-HC 2.8.5 |
|---|---|---|---|
| Window on screen | **0.07 s** | 1.09 s | 1.52 s |
| First frame, 1080p H.264 | **0.42 s** | 1.58 s | 2.40 s |
| First frame, 4K 60 fps HEVC | **0.43 s** | 1.62 s | 2.35 s |
| Memory with no file open | 105 MB | 15 MB | **11 MB** |
| CPU on 1080p (single core) | 8.0 % | 3.4 % | **2.1 %** |
| CPU on 4K 60 fps (single core) | **7.6 %** | 7.9 % | 7.8 % |
| Seek during playback | 0.10 s, frame-exact | 0.15 s, frame-exact | **0.04 s**, up to 0.6 s off |
| Colour error (of 255) | **0.5** | 1 | 1 |

Test startup on your own PC with `set MOONBOW_TRACE=1`, launch Moonbow with a video, and open `%TEMP%\moonbow-trace.txt`.

---

## Everything included

<details>
<summary><b>Full breakdown of all 317 settings, 92 commands, and 84 media formats</b></summary>
<br>

- **Playback & Cinema:** Frame-exact seekbar thumbnails, chapters, A-B loop, gapless queue, bookmarks, audio-fingerprint intro skip (local episode comparison), Next Episode overlay, hold-for-2× and mouse gestures, DVD & Blu-ray `.iso` / `VIDEO_TS` / `BDMV` menus, 4×4 PNG contact sheet generator, and lossless A-B clip export.
- **Video & GPU:** Zero-copy D3D11VA crop, CAS sharpening, and deinterlacing; quality presets & scalers; NVIDIA RTX VSR / Intel VSR; RTX Video HDR; HDR tone mapping; debanding; AMD Fluid Motion Video; custom `.glsl` shaders; battery-aware Fast preset.
- **Colorist Mode (off until enabled):** Separate multi-monitor Video Scopes window (`Ctrl+Shift+W`) with waveform, RGB/YCbCr parade, vectorscope (75%/100% targets, skin line, 2×/4× zoom), histogram, and CIE 1931 xy diagram. GPU overlays: false color (`Ctrl+Shift+E`), zebras (`Ctrl+Shift+Z`), clipping (`Ctrl+Shift+C`), single channels, frame guides (`Ctrl+Shift+G`), color picker (`Ctrl+Shift+K`). Full 4-wheel grading window (`Ctrl+Shift+A`) with Look presets, SMPTE timecode, curves, white balance, before/after split (`Ctrl+Shift+D`), and `.cube` LUT import/export.
- **Audio & Metering:** Separate Meters window (`Ctrl+Shift+M`) with calibrated VU needles, pre-fader EBU R128 loudness (`I`, `M`, `S`, `LRA`), goniometer, correlation, balance, and spectrum. Non-destructive EBU R128 loudness scanner & target gain normalization, Dialogue boost, WASAPI Exclusive, AC3/E-AC3/DTS/DTS-HD/TrueHD passthrough, volume up to 200%, 10-band EQ.
- **Music & Subtitles:** Word-synced `.lrc` & embedded lyrics, Lyrics-Only TV mode, 1–12 s crossfade, custom fast tag reader (MP3, FLAC, Ogg, Opus, M4A, WAV, AIFF, APE, WavPack) + Windows Explorer cover thumbnails, Last.fm & ListenBrainz scrobbling, Discord status, podcast/audiobook resume. Dual subtitles, live frame styling, OpenSubtitles search & auto-download.
- **Torrents & Library:** RAM-only `.torrent` and `magnet:` streaming (512 MB default cap, SOCKS5 proxy, UPnP/NAT-PMP), seasons & episode cards, Smart Views, live folder watcher, TMDB/TVmaze optional metadata (user API key encrypted with Windows DPAPI).
- **Control & Customization:** `Ctrl+K` command palette (tracks, chapters, bookmarks, toggles, SMPTE timecode jump), detached frameless always-on-top windows, LAN mobile web remote (QR code + PIN), Named Pipe JSON IPC server + global media hotkeys, Basic (40) / All (317) / Modified settings filters, profile export/import, live-reloaded JSON skins (Dark, Light, Black OLED, High Contrast, Sepia), custom keymap & YouTube preset.

</details>

---

## Install

1. **Windows Installer (recommended):** Download [`Moonbow-windows-x64-setup.exe`](https://github.com/Piwqust/moonbow/releases/latest/download/Moonbow-windows-x64-setup.exe) (~46 MB). Installs per-user under `%LOCALAPPDATA%\Programs\Moonbow` with built-in multi-version switching and rollback.
2. **Portable ZIP:** Download [`Moonbow-windows-x64.zip`](https://github.com/Piwqust/moonbow/releases/latest/download/Moonbow-windows-x64.zip) (~48 MB). Ships with `portable.txt` so all settings and history stay in `Data\` beside `Moonbow.exe`.
3. **Scoop:**
   ```powershell
   scoop bucket add moonbow https://github.com/Piwqust/moonbow
   scoop install moonbow
   ```

> [!TIP]
> Because releases do not yet carry a paid EV code-signing certificate, Windows SmartScreen will prompt on first launch. Click **More info → Run anyway**. Every release publishes `.sha256` checksums alongside the full source code.

---

## Keyboard shortcuts

| Action | Shortcut | Action | Shortcut |
|---|---|---|---|
| Command palette | `Ctrl+K` | Video scopes | `Ctrl+Shift+W` |
| Play / Pause | `Space` | Color grading | `Ctrl+Shift+A` |
| Fullscreen | `F` | Audio meters rack | `Ctrl+Shift+M` |
| Seek ±10 s | `Left` / `Right` | False color / Zebras | `Ctrl+Shift+E` / `Z` |
| Picture-in-Picture | `I` | Before / After wipe | `Ctrl+Shift+D` |
| Playback stats | `Ctrl+Shift+I` | All 92 commands | [Keys reference](https://moonbow.angleford.co/keys/) |

---

## Build from source

Requires **Windows 10/11 x64**, **Visual Studio 2022** (MSVC v143 C++20 desktop workload), and **PowerShell 7+**:

```powershell
# 1. Fetch pinned libmpv and build libtorrent/Boost (cached afterwards)
./tools/fetch-libmpv.ps1 -Tag 20261017
./tools/fetch-libtorrent.ps1

# 2. Compile Moonbow.exe, MoonbowThumbs.dll, and run core tests
cmd /c build.bat
cmd /c tests\build-tests.bat
```

Architecture notes live in [`ARCHITECTURE.md`](ARCHITECTURE.md), UI design tokens in [`design/DESIGN.md`](design/DESIGN.md), and custom skin documentation in [`design/SKINS.md`](design/SKINS.md).

---

## Reporting a problem

Found a bug, visual glitch, or missing capability? Open an issue on [GitHub Issues](https://github.com/Piwqust/moonbow/issues/new/choose). Both English and Russian reports are welcome (see [`CONTRIBUTING.md`](CONTRIBUTING.md)).

Logs and crash minidumps are written locally to `%APPDATA%\Moonbow\logs\` (nothing is ever uploaded automatically).

---

<p align="center">
  GNU General Public License v3.0 · <a href="LICENSE">LICENSE</a> · <a href="THIRD_PARTY_NOTICES.md">Third-Party Notices</a>
</p>
