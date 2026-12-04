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

## Build

`python build.py` turns index.src.html into index.html with the command list, sections.js and the screenshots inlined
(data URIs, so WebGL can read them when the page is opened from disk). Assets: modes/*.jpg (from the 2026-12-01
archive shots), frame.jpg (orvey), logo.png (res/moonbow.ico).

## Open before publishing

- Re-shoot the window screenshots with better demo media (the archive ones show stock frames).
- frame.jpg is drawn in orvey; a still from an open film (Tears of Steel, Sintel) with its own subtitle is better.
- 0.4 s is from qa/perf/compare on Moonbow 0.2.0: measure again on the release build.
- Canonical domain moonbow.angleford.co is assumed (it was the old site's).
