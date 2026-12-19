# Moonbow website

https://moonbow.angleford.co: English at `/`, Russian at `/ru/`. The home page plus one page for each part of the
player (video, library, music, subtitles, torrents, colorist, control, looks, privacy) and the install and roadmap
pages. No framework and no third-party scripts. The design and why it looks this way: [DESIGN.md](DESIGN.md).

## Build

Pillow is needed (`py -3.12` has it here).

```powershell
py -3.12 build.py           # out/: every page in both languages, to open from disk
py -3.12 build.py --dist    # dist/ for the server: pictures as WebP files, the home script in app.js
```

`index.src.html` is the home page's source, in Russian. The English page is made from it by `i18n_en.py`; the build
stops if a translation no longer matches the source or if any Cyrillic is left on an English page. The command search
reads `actions.json`: `python site/extract_actions.py` (run from the repo root) takes the names and keys from
`src/app/Actions.cpp` and `i18n/ru.json`. Search words: `keywords.json` and `keywords.en.json`.

The other pages are `pages/<slug>.src.html`, each holding both languages: `<ru>…</ru><en>…</en>` blocks and
`{{русский||English}}` pairs. `@slug#part` links to another page, `%name.jpg` is a picture from `pages/img/<lang>/` or
`pages/img/common/`, and `<!--COMMANDS-->` on the control page becomes the full command list. Every page shares
`pages/_shell.html`, `_shell.css`, the nav and footer of `_nav.css`, `site.js` and `head.js`; the page list and
the menu live in `pages/pages.py`. The scroll moments in `assets/moments/` are copies of the design-taste kit,
unchanged.

## Window screenshots

Real captures of the current `build\Moonbow.exe`, taken in hidden `--automation` instances (nothing shows on
screen). The demo films, series and albums have made-up titles over real photos, NASA and NOAA footage and old prints;
`shots-tools/stills.json` names each file, its author and licence, and so does `THIRD_PARTY_NOTICES.md`. Never generated
pictures.

```powershell
py -3.12 site/shots-tools/fetch-stills.py                  # the photos, prints and clips, once
node site/shots-tools/make-media.mjs --lang ru             # the demo library in %TEMP%\moonbow-site2; then --lang en
powershell -File site/shots-tools/capture.ps1 -Language ru # and themes.ps1, capture-instruments.ps1; then -Language en
py -3.12 site/make-pictures.py                             # shots-raw*/ -> modes*/ (desktop) and modes-m*/ (phone)
py -3.12 site/make-page-pictures.py                        # shots-raw*/ -> pages/img/{ru,en}/ for the inner pages
```

`shots-raw*/` (the PNGs) are not committed.

## Deploy

```bash
MOONBOW_SSH=user@host MOONBOW_SSH_PORT=2222 MOONBOW_SSH_KEY=~/.ssh/key site/deploy/deploy.sh
```

It builds `dist/` and swaps it onto the server with one rename; the previous site stays as `<root>.old`. The server
block is [deploy/Caddyfile](deploy/Caddyfile): security headers, the 404 page and the optional update mirror at
`/update/` that `src/app/Updater.h` reads when GitHub cannot be reached.
