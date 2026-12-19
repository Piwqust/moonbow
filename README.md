<p align="center"><a href="https://moonbow.angleford.co"><img src="docs/images/en/banner.jpg" alt="Moonbow: the Windows player that replaces VLC" width="100%"></a></p>

<p align="center">
  <b>The Windows player that replaces VLC.</b><br>
  Films, series, music, torrents and subtitles in one window. Free and open source.<br><br>
  <a href="https://github.com/Piwqust/moonbow/releases/latest/download/Moonbow-windows-x64-setup.exe"><b>Download for Windows</b></a> ·
  <a href="https://moonbow.angleford.co">Website</a> ·
  <a href="README.ru.md">По-русски</a>
</p>

---

Moonbow plays through [libmpv](https://mpv.io) (the engine of mpv) and wraps it in its own interface, written in C++
with Direct2D for Windows 10 and 11. It opens a 1080p film in 0.42 seconds from a double-click, about four times faster
than VLC on the same PC ([measurement](qa/perf/compare)).

| | |
|---|---|
| <img src="docs/images/en/hero.jpg" alt="A film with subtitles"> | <img src="docs/images/en/series.jpg" alt="A season of a series"> |
| **Film.** The picture, subtitles that never jump and a control bar that hides itself. | **Series.** Seasons in order, and the spot where you stopped in every episode. |
| <img src="docs/images/en/music-lyrics.jpg" alt="Music with synced lyrics"> | <img src="docs/images/en/palette.jpg" alt="The Ctrl+K command search"> |
| **Music.** The cover and synced lyrics, word by word like karaoke. | **Ctrl+K.** Every command and setting by name. |
| <img src="docs/images/en/falsecolor.jpg" alt="False colour over the frame"> | <img src="docs/images/en/home-light.jpg" alt="The library in the light theme"> |
| **Colorist.** False colour, zebras, video scopes and colour grading. | **Five looks.** Dark, light, OLED black, high contrast and sepia. |

## What is inside

- **Only what you need.** The first start asks how much Moonbow you want: only the player, the player with a library, or
  everything. A part you leave out is gone from the menus and does no work, and one switch brings it back.
- **Playback.** Every format mpv plays, hardware decoding, HDR, 4K, gapless music and crossfade, A-B loops,
  picture in picture, separate windows, skipping intros and credits, color that fits your screen, 360° video, a zoom
  that goes to the pointer, cameras.
- **Animations.** Telegram stickers (`.tgs`), Lottie (`.json`, `.lottie`) and animated SVG play like any video: seek, slow
  down, step frame by frame, save as GIF or MP4.
- **Several files at once.** `G` shows the queue as a grid, up to 16 pictures that play together. A click gives one of them
  the sound and the controls.
- **Play on TV.** DLNA TVs and speakers, Chromecast. Moonbow stays the remote control, and what the TV can't play is
  converted on the way, subtitles included.
- **Save as.** The whole file or an A-B part of it as MP4, MP3, FLAC, GIF or an exact copy (`Ctrl+S`).
- **Library.** Films, series by season with Continue Watching (and a way to say by hand what is a series), music by
  album and artist, a live folder watcher, covers in Explorer for audio files.
- **Steady.** A report with a dump of every thread when the window freezes, a safe start with default settings after
  two failed starts, a pause when the headphones are unplugged, a radio that reconnects when its stream is cut.
- **Torrents.** Add a `.torrent` or a magnet link and it plays: nothing is written to your drive. A SOCKS5 proxy
  for providers that cut BitTorrent.
- **Subtitles.** Search and download from OpenSubtitles, five styles (Standard, Shadow, Box, Yellow, Classic), dual subtitles.
- **Music.** Synced lyrics from `.lrc` files and LRCLIB, word-by-word karaoke, a waveform seek bar, Last.fm scrobbling,
  an internet radio directory, podcasts that go on where you stopped, a tag editor for one song or many.
- **Sound.** EBU R128 loudness meters, non-destructive loudness normalisation (measured once for the whole music
  library, by track or by album), dialogue boost, VU meters, spectrum, goniometer, a pause while another app plays sound.
- **Colorist.** Waveform, parade, vectorscope, histogram and CIE scopes; false colour, zebras, frame guides,
  colour wheels, curves and `.cube` LUTs, before / after.
- **Control.** The Ctrl+K command search, a phone remote over Wi-Fi (QR code and PIN), global media keys,
  the key layouts of VLC, Media Player Classic and YouTube, a JSON pipe for scripts.
- **Privacy.** No telemetry and no account. Everything online is off until you turn it on, except a daily
  update check you can switch off.

## Moonbow and VLC

| Out of the box, as of 1 December 2026 | Moonbow | VLC 3.0.24 |
|---|---|---|
| First frame of a 1080p film | **0.42 s** | 1.58 s |
| Torrents and magnet links | plays at once | third-party plugin |
| Series by season, Continue Watching | yes | no |
| Synced lyrics | yes | no |
| Video scopes and EBU R128 meters | yes | no |
| Any command by name (Ctrl+K) | yes | no |
| Memory with no file open | 105 MB | **15 MB** |
| Platforms | Windows only | **Windows, macOS, Linux** |

Speed: medians from [qa/perf/compare](qa/perf/compare), measured on 21 November 2026 with Moonbow 0.2.0. Found a
mistake? [Open an issue](https://github.com/Piwqust/moonbow/issues).

## Install

1. **Installer:** [`Moonbow-windows-x64-setup.exe`](https://github.com/Piwqust/moonbow/releases/latest/download/Moonbow-windows-x64-setup.exe)
   (about 52 MB), for the current user, no administrator rights.
2. **Portable:** [`Moonbow-windows-x64.zip`](https://github.com/Piwqust/moonbow/releases/latest/download/Moonbow-windows-x64.zip):
   settings and history stay in `Data\` beside `Moonbow.exe`.
3. **Scoop:**
   ```powershell
   scoop bucket add moonbow https://github.com/Piwqust/moonbow
   scoop install moonbow
   ```

The builds are not signed with a paid certificate yet, so SmartScreen asks on the first start: **More info**, then
**Run anyway**. Every file of a release has a `.sha256` beside it, and updates are signed with Moonbow's own key.

## Keyboard

| Action | Key | Action | Key |
|---|---|---|---|
| All commands | `Ctrl+K` | Play / pause | `Space` |
| Fullscreen | `F` | Seek 10 s | `←` `→` |
| Picture in picture | `Ctrl+Shift+P` | Snapshot | `Ctrl+Shift+S` |
| Next subtitles | `V` | Audio meters | `Ctrl+Shift+M` |
| Video scopes | `Ctrl+Shift+W` | Colour grading | `Ctrl+Shift+A` |

All 98 commands and their keys are in the app under `F1`.

On the command line: `Moonbow.exe film.mkv --start=1:02:03 --fullscreen --play-and-exit`, and `--enqueue` adds to the
queue of the window that is open.

## Build from source

Windows 10 or 11 x64 and Visual Studio 2022 with the C++ desktop workload:

```powershell
powershell -ExecutionPolicy Bypass -File tools\fetch-libmpv.ps1 -Tag 20261017
powershell -ExecutionPolicy Bypass -File tools\fetch-libtorrent.ps1
powershell -ExecutionPolicy Bypass -File tools\fetch-webview2.ps1
cmd /c build.bat
cmd /c tests\build-tests.bat
```

How the code is laid out: [ARCHITECTURE.md](ARCHITECTURE.md). The look: [design/DESIGN.md](design/DESIGN.md), skins:
[design/SKINS.md](design/SKINS.md). The website lives in [site/](site/README.md).

## Reporting a problem

Open an [issue](https://github.com/Piwqust/moonbow/issues/new/choose); English and Russian are both fine
([CONTRIBUTING.md](CONTRIBUTING.md)). Logs and crash reports are kept on your PC in `%APPDATA%\Moonbow\logs\` and are
never sent anywhere by themselves: **Settings → General → Diagnostics → Logs and crash reports** opens them.

<p align="center">GNU General Public License v3.0 · <a href="LICENSE">LICENSE</a> · <a href="THIRD_PARTY_NOTICES.md">Third-party notices</a> · <a href="THIRD_PARTY_NOTICES.md#example-pictures">Photo credits</a></p>
