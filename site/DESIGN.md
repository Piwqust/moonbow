# Moonbow site: design record

Approved by the owner on 2026-12-04 after four rejected rounds ("вот это выглядит интереснее всего… можно продолжать").
Sample site chosen by the owner: raycast.com. Owner's asks: show the interface first (its motion, its many forms),
more animated shaders like the hero.

## Concept card

```
Idea:        the player Windows people switch to from VLC, shown by its own interface
Metaphor:    a moonbow: moonlight split into a pale spectrum (the app icon is one)
Signature:   one Moonbow window that rebuilds itself as you scroll (library, film, series, music, colorist,
             torrents), each change a band of moonlight crossing the window (WebGL wipe between real screenshots)
Emotion:     a quiet night sky, then the product working in front of you
Motion verb: light passes over it
Screenshot:  the hero: a grainy moonbow arc behind "Плеер для Windows, который заменит VLC"
```

## System

- Palette: ground #07080B, surface #0E0F14, ink #F3F3F5, muted #9B9CA4, faint #8E8F99 (4.5:1 on ground),
  line rgba(255,255,255,.08). Colour lives only in the light (spectrum: cool blue inside, mint, amber, rose outside,
  62 % saturated, so it reads as moonlight). No violet.
- Type: Onest (the brand font, bundled in the app) 560-640 for headings, tracking -0.03 to -0.035 em; body 17-19 px;
  system mono (Cascadia Mono / Consolas) only for keys and the Scoop command.
- Shape: windows 12 px, buttons 9 px, keys 4-6 px.
- Motion: one ease cubic-bezier(.2,.7,.2,1); one clock (`Clock` in the page script) drives every canvas; canvases
  pause off screen; reduced motion draws one still frame and unpins the modes section.

## Sections

1. Hero: moonbow shader (stippled light, secondary bow with reversed colours, stars as on the icon), one white CTA,
   Scoop chip. The bow's radius follows the screen shape so it reads on a phone.
2. Modes (pinned, 620vh): six real screenshots, moonlight-band wipe; scopes and grade windows slide out at colorist.
3. Ctrl+K: live search over the 82 commands from src/app/Actions.cpp (Russian names from i18n/ru.json, keywords in
   keywords.json); a run command answers in the window (OSD, subtitle line, volume, pause).
4. Themes: dark/light, round moonlight wipe from the click point.
5. Close: moonlight on night water with the bow mirrored; download.

Added 2026-12-09 (owner: "fill the site with everything about the player, a roadmap and so on"), all facts from
README, CHANGELOG and STATUS.md:

- Everything inside (after Ctrl+K): sticky heading with the main keys, a numbered spec sheet of ten areas; a
  spectrum line runs under a row on hover.
- Install (after the looks): installer, portable zip, Scoop as three cards; SmartScreen and .sha256 note.
- Roadmap: releases 17 Oct → 0.5 on a line that fills with moonlight as you scroll and stops at the latest
  release; "Next" (winget, mpv 0.42) and "Exploring" (Whisper subtitles, DLNA/Chromecast) stay grey. Update the
  list with every release.
- Questions: native details/summary.

## Build

`python build.py` turns index.src.html into index.html with the command list, sections.js and the screenshots inlined
(data URIs, so WebGL can read them when the page is opened from disk). Assets: modes/*.jpg (from the 2026-12-01
archive shots), frame.jpg (orvey), logo.png (res/moonbow.ico).

## Open before publishing

- Re-shoot the window screenshots with better demo media (the archive ones show stock frames).
- frame.jpg is drawn in orvey; a still from an open film (Tears of Steel, Sintel) with its own subtitle is better.
- 0.4 s is from qa/perf/compare on Moonbow 0.2.0: measure again on the release build.
- Canonical domain moonbow.angleford.co is assumed (it was the old site's).

## Rounds 5-8 (2026-12-04, owner: "do what the critics recommend, re-shoot anything")

- Window shots are re-taken from the current app in hidden --automation instances: `../shots-tools/`
  (`make-media.mjs` builds a demo library from 27 cohesive stills drawn in orvey, kept in
  %TEMP%\moonbow-site\photos-orvey; `capture.ps1`, `themes.ps1` (five skins, same history),
  `capture-instruments.ps1`). Raw PNGs in `shots-raw/`, page sizes in `modes/` (desktop) and `modes-m/`
  (4:5 phone crops). Since 2026-12-19 the stills are real photos, NASA and NOAA footage and old prints, listed in shots-tools/stills.json.
- Rhythm: hero centred (music window peeking inside the bow; the bow lowers onto it with scroll and spills
  its spectrum on the window edge), modes split (big index left, window right, scale varies per mode),
  palette centred, VS split (giant 0,42 and a ledger), looks mirrored (five real skins, wipe rises as a bow),
  close centred, footer in columns.
- Font: Onest woff2, preloaded, swap with a metric-matched fallback (Segoe UI at 93.5 %).
- `py -3.12 build.py --dist` writes `dist/` (WebP pictures beside the HTML) for a real server;
  `py -3.12 build.py` writes `out/` to open from disk.
- QA on dist: audit 0 FAIL 0 WARN, axe 0, CLS 0.039 / 0.005, phone LCP 0.7 s at 60 fps.
  Outside critics: 6.55, 6.75, 7.15, 7.1, 7.2 (each a fresh agent). They keep naming the Raycast hero
  skeleton and the headline defined by a competitor; both are the owner's choices.

## Inner pages (December 2026)

One page for each part of the player: video, library, music, subtitles, torrents, colorist, control, looks,
privacy, plus install and roadmap. They keep the home page's look (Onest, the dark ground, the moonlight
spectrum) and are laid out by the design-taste-frontend skill's rules: one section per screen, edges on the
1280 wrap, words on columns 1-5 and the picture on 6-12, every hero entering once, one scroll moment a page
from the kit (pinned chapters, liquid type, word highlight, counter rolls, iris, letters assemble, marquee,
line carries colour; copies in `assets/moments/`, unchanged). Every picture is a real capture of Moonbow
(`make-page-pictures.py`); the phone remote is the player's own `WebRemote.cpp` page rendered with a stub
state. Facts come from the code: settings, defaults, keys and the 82 commands of `actions.json`.

Checks: copy-lint 0 FAIL on all eleven pages; consistency 0 FAIL on nine, the other two only on the kit's
own iris and marquee layers (waived in `.taste-skill/waivers.json`). The finish gate on the video page ended
OPEN after three rounds, on layout-checker findings for the formats table and the phone framing of the
pinned chapters.
