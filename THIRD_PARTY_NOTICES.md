# Third-party notices

Moonbow is licensed under the GNU General Public License v3.0 or later ([LICENSE](LICENSE)). It includes or uses the
following works. Their licenses apply to those parts.

## Shipped with Moonbow

### libmpv (mpv) and the libraries it is built with

`libmpv-2.dll` in the installer and the zip is the libmpv build `mpv-dev-x86_64-20261017-git-dde0671072` from
[shinchiro/mpv-winbuild-cmake](https://github.com/shinchiro/mpv-winbuild-cmake/releases/tag/20261017). It contains
[mpv](https://mpv.io) and the libraries that build links in, including [FFmpeg](https://ffmpeg.org), libass,
libplacebo, FreeType, HarfBuzz and others.

- License: this build is distributed under the **GNU General Public License v3**, because mpv and FFmpeg are built
  with their GPL parts enabled.
- Corresponding source: mpv at commit
  [`dde0671072`](https://github.com/mpv-player/mpv/commit/dde0671072); the exact versions of every other library
  and the build scripts are in shinchiro/mpv-winbuild-cmake at the
  [`20261017`](https://github.com/shinchiro/mpv-winbuild-cmake/releases/tag/20261017) release.

### libtorrent and Boost

Torrent streaming uses [libtorrent](https://libtorrent.org) 2.0.16 (BSD 3-Clause License), built into `Moonbow.exe`
from the [release sources](https://github.com/arvidn/libtorrent/releases/tag/v2.0.16) with
[`tools/libtorrent-moonbow.patch`](tools/libtorrent-moonbow.patch). It uses headers of
[Boost](https://www.boost.org) 1.92.0 ([Boost Software License 1.0](https://www.boost.org/LICENSE_1_0.txt)). libtorrent
includes an ed25519 implementation by Orson Peters (zlib License), `puff.c` by Mark Adler (zlib License) and
public-domain SHA-1 and SHA-256 code.

```
libtorrent: Copyright (c) 2003-2020, Arvid Norberg
All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions
are met:

    * Redistributions of source code must retain the above copyright
      notice, this list of conditions and the following disclaimer.
    * Redistributions in binary form must reproduce the above copyright
      notice, this list of conditions and the following disclaimer in
      the documentation and/or other materials provided with the distribution.
    * Neither the name of the author nor the names of its
      contributors may be used to endorse or promote products derived
      from this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT OWNER OR CONTRIBUTORS BE
LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
POSSIBILITY OF SUCH DAMAGE.
```

### Fonts

| Font | Files | License |
| --- | --- | --- |
| [Inter](https://github.com/rsms/inter), © The Inter Project Authors | `res/fonts/Inter-*.ttf` | SIL Open Font License 1.1, [res/fonts/Inter-LICENSE.txt](res/fonts/Inter-LICENSE.txt) |
| [Onest](https://github.com/googlefonts/onest), © The Onest Project Authors | `res/fonts/Onest-Variable.ttf` | SIL Open Font License 1.1, [res/fonts/Onest-LICENSE.txt](res/fonts/Onest-LICENSE.txt) |

### Code and shaders

- `res/shaders/moonbow-cas.glsl`: contrast-adaptive sharpening after
  [AMD FidelityFX CAS](https://github.com/GPUOpen-Effects/FidelityFX-CAS), MIT License.

### Interface design and icons

The window layout, the type scale and the icon set (`design/icons`) are adapted from
[**VLC Redesign**](https://www.figma.com/community/file/1691465999134370980/vlc-redesign) by Juxtopposed (Figma
Community), licensed under [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/). Changes: a monochrome
palette, Moonbow's own name and logo, a Russian interface, and many screens and controls that the design does not
have (music, lyrics, subtitle styles, statistics, the installer and others). The
reference exports in `design/ref` and `design/ref/components` are frames of that file. Juxtopposed does not endorse
Moonbow, and Moonbow is not affiliated with VLC or VideoLAN.

### Example pictures

The films and covers in the first-run window and the frame behind the subtitle example in Settings
(`res/images/onboarding.jpg`, `res/images/subtitle-frame.jpg`). Changes: cropped and scaled. Their authors do not
endorse Moonbow.

| Work | License |
| --- | --- |
| [Big Buck Bunny](https://commons.wikimedia.org/wiki/File:BBB-Bunny.png), © 2008 Blender Foundation, www.bigbuckbunny.org | [CC BY 3.0](https://creativecommons.org/licenses/by/3.0/) |
| [Caminandes: Llamigos](https://commons.wikimedia.org/wiki/File:Blender_Foundation_-_Caminandes_-_Episode_3_-_Llamigos_-_Koro_and_Oti_share_more_food_to_eat_at_night.png), Blender Foundation, caminandes.com | [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/) |
| [Cosmos Laundromat](https://commons.wikimedia.org/wiki/File:Franck_the_caterpillar.jpg), Blender Foundation, gooseberry.blender.org | [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/) |
| Prints by Ohara Koson (1877–1945) from the [Rijksmuseum](https://commons.wikimedia.org/wiki/Category:Prints_by_Ohara_Koson_in_the_Rijksmuseum_Amsterdam): RP-P-2001-735, RP-P-1999-389, RP-P-2000-348, RP-P-1999-503, RP-P-1999-520, RP-P-1999-442 | public domain, CC0 |

## Used by the website (`site/`)

| Work | License |
| --- | --- |
| [Onest](https://github.com/googlefonts/onest) | SIL Open Font License 1.1 |
| [Pillow](https://python-pillow.org) (build only, image conversion) | MIT-CMU |
| Film stills and album covers of the made-up demo media on the screenshots | drawn for Moonbow with an image model; no third-party photographs |

The website has no third-party scripts: its WebGL shaders and its code are Moonbow's own (GPL-3.0).

## Optional, not shipped

- [yt-dlp](https://github.com/yt-dlp/yt-dlp) (Unlicense) is used only if you put `yt-dlp.exe` next to Moonbow.
- Online services, only when you turn them on: [LRCLIB](https://lrclib.net), [OpenSubtitles](https://www.opensubtitles.com),
  [TMDB](https://www.themoviedb.org) (this product uses the TMDB API but is not endorsed or certified by TMDB).
