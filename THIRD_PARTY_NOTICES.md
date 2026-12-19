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

### rlottie

Telegram stickers and Lottie animations are drawn by [rlottie](https://github.com/TelegramMessenger/rlottie) (Telegram's
version of Samsung's library, commit `67f103bc8b625f2a4a9e94f1d8c7bd84c5a08d1d`), built into `Moonbow.exe` from
[`third_party/rlottie`](third_party/rlottie), where its source, the list of changes ([MOONBOW.md](third_party/rlottie/MOONBOW.md))
and all the licenses are.

- License: GNU Lesser General Public License 2.1 or later, © Samsung Electronics Co., Ltd.
- It includes parts of FreeType (FreeType License, © The FreeType Project), pixman (MIT License), RapidJSON (MIT License, © THL A29
  Limited and Milo Yip) and stb_image (public domain or MIT License, © Sean Barrett). Moonbow also unpacks `.tgs` and
  `.lottie` files with that stb_image.

### lottie-web

Lottie animations with text, expressions or effects are drawn by [lottie-web](https://github.com/airbnb/lottie-web) 5.13.0
(`res/lottie.min.js`) inside the WebView2 of Windows. MIT License:

```
Copyright (c) 2015 Bodymovin

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

### Microsoft WebView2 SDK

The loader of [Microsoft.Web.WebView2](https://www.nuget.org/packages/Microsoft.Web.WebView2) 1.0.4314.35 is built into
`Moonbow.exe`; the browser itself is a part of Windows and is not shipped.

```
Copyright (C) Microsoft Corporation. All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are
met:

   * Redistributions of source code must retain the above copyright
notice, this list of conditions and the following disclaimer.
   * Redistributions in binary form must reproduce the above
copyright notice, this list of conditions and the following disclaimer
in the documentation and/or other materials provided with the
distribution.
   * The name of Microsoft Corporation, or the names of its contributors
may not be used to endorse or promote products derived from this
software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
"AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
(INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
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

The photos, clips and prints in Moonbow's own pictures (`res/images/onboarding.jpg`, `res/images/subtitle-frame.jpg`)
and in the screenshots of the website and the READMEs, from Wikimedia Commons. Changes: cropped, scaled and shown as
films, episodes and album covers with made-up titles. Their authors do not endorse Moonbow. None of them is made by an
image model.

| Work | Author | License |
| --- | --- | --- |
| [A cabin under the northern lights, Alaska](https://commons.wikimedia.org/wiki/File:Alaska_Northern_Lights_(30180082671).jpg) | Bureau of Land Management | public domain |
| [A tent under the northern lights, Alaska](https://commons.wikimedia.org/wiki/File:-mypubliclandsroadtrip_2016-_Take_the_Backroads,_Steese_Highway_(27857465220).jpg) | Bureau of Land Management | public domain |
| [Alaskan Aurora Time Lapse (video)](https://commons.wikimedia.org/wiki/File:Alaskan_Aurora_Time_Lapse_(SVS15077).webm) | NASA / Mike Toillion | public domain |
| [Aurora over a forest](https://commons.wikimedia.org/wiki/File:Aurora_Boreal_Marco_Brotto-4.jpg) | Marco Brotto | [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/) |
| [Aurora over a river](https://commons.wikimedia.org/wiki/File:Aurora_Boreal_Marco_Brotto-3.jpg) | Marco Brotto | [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/) |
| [A moonbow at the beach of Spiekeroog](https://commons.wikimedia.org/wiki/File:Moonbow_at_the_beach_of_Spiekeroog,_Germany_01.jpg) | Stephan Sprinz | [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/) |
| [Pallas's cat looking out of its den](https://commons.wikimedia.org/wiki/File:Otocolobus_manul_at_WHF_Marley_Farm_3_-_January_2009.jpg) | Nick Jewell | [CC BY 2.0](https://creativecommons.org/licenses/by/2.0/) |
| [Pallas's cat](https://commons.wikimedia.org/wiki/File:Pallas_Cat_(Otocolobus_manul),_Diergaarde_Blijdorp.jpg) | Spencer Wright | [CC BY 2.0](https://creativecommons.org/licenses/by/2.0/) |
| [Shoebill](https://commons.wikimedia.org/wiki/File:Shoebill_-_pretty_it_ain't!2.jpg) | Hjalmar Gislason | [CC BY 2.0](https://creativecommons.org/licenses/by/2.0/) |
| [Shoebill with its wings spread](https://commons.wikimedia.org/wiki/File:Shoebill_(8558955089).jpg) | Michael Gwyther-Jones | [CC BY 2.0](https://creativecommons.org/licenses/by/2.0/) |
| [Tarsier, Bohol](https://commons.wikimedia.org/wiki/File:Tarsiers_of_Bohol_-_Bohol1892.jpg) | lumoplank | CC0 |
| [Fennec fox asleep](https://commons.wikimedia.org/wiki/File:Fennec_Fox_sleeping_(9163012515).jpg) | Daniel Ramirez | [CC BY 2.0](https://creativecommons.org/licenses/by/2.0/) |
| [Rabbit in Richmond](https://commons.wikimedia.org/wiki/File:Rabbit_in_Richmond_BC.jpg) | NeovimUser | [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/) |
| [“Buller” the rabbit](https://commons.wikimedia.org/wiki/File:%22Buller%22_the_rabbit_2011-07-14.jpg) | Kristoffer Trolle | [CC BY 2.0](https://creativecommons.org/licenses/by/2.0/) |
| [Red panda](https://commons.wikimedia.org/wiki/File:Red_panda(Ailurus_fulgens).jpg) | Mathias Appel | CC0 |
| [Red panda](https://commons.wikimedia.org/wiki/File:MC_Kleiner_Panda.jpg) | Christian Mehlführer | [CC BY 2.5](https://creativecommons.org/licenses/by/2.5/) |
| [Capybaras on a lake](https://commons.wikimedia.org/wiki/File:%D0%9A%D0%B0%D0%BF%D0%B8%D0%B1%D0%B0%D1%80%D1%8B_%D0%BD%D0%B0_%D0%BE%D0%B7%D0%B5%D1%80%D0%B5.jpg) | Kitenok13 | [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/) |
| [Jellyfish, Mariana Trench (video)](https://commons.wikimedia.org/wiki/File:Jellyfish_-_Deepwater_Exploration_of_the_Marianas_expedition_-_April_24,_2016.webm) | NOAA Ocean Exploration | public domain |
| [Spotted jellies, Vancouver (video)](https://commons.wikimedia.org/wiki/File:Spotted_jelly_(Mastigias_papua)_in_Vancouver.webm) | Madison Lipari | [CC BY 2.0](https://creativecommons.org/licenses/by/2.0/) |
| [Pacific sea nettle (video)](https://commons.wikimedia.org/wiki/File:Pacific_sea_nettle_jellyfish_(Chrysaora_fuscescens).webm) | Guillaume Paumier | [CC BY 3.0](https://creativecommons.org/licenses/by/3.0/) |
| [Mountain Landscape with Rainbow, about 1810](https://commons.wikimedia.org/wiki/File:Caspar_David_Friedrich_-_Gebirgslandschaft_mit_Regenbogen.jpg) | Caspar David Friedrich | public domain |
| [Prints](https://commons.wikimedia.org/wiki/Category:Prints_by_Ohara_Koson_in_the_Rijksmuseum_Amsterdam) RP-P-2001-735, RP-P-1999-389, RP-P-2000-348, RP-P-1999-503, RP-P-1999-520, RP-P-1999-442 | Ohara Koson (1877–1945), Rijksmuseum | CC0 |

## Used by the website (`site/`)

| Work | License |
| --- | --- |
| [Onest](https://github.com/googlefonts/onest) | SIL Open Font License 1.1 |
| [Pillow](https://python-pillow.org) (build only, image conversion) | MIT-CMU |
| Film stills and album covers of the made-up demo media on the screenshots | see [Example pictures](#example-pictures) |

The website has no third-party scripts: its WebGL shaders and its code are Moonbow's own (GPL-3.0).

## Optional, not shipped

- [yt-dlp](https://github.com/yt-dlp/yt-dlp) (Unlicense) is used only if you put `yt-dlp.exe` next to Moonbow.
- Online services, only when you turn them on: [LRCLIB](https://lrclib.net), [OpenSubtitles](https://www.opensubtitles.com),
  [TMDB](https://www.themoviedb.org) (this product uses the TMDB API but is not endorsed or certified by TMDB).
