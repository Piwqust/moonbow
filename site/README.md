# Moonbow website

https://moonbow.angleford.co: English at `/`, Russian at `/ru/`. One static page per language, no framework and no
third-party scripts. The design and why it looks this way: [DESIGN.md](DESIGN.md).

## Build

```powershell
python build.py           # index.html (English) and index.ru.html: everything inline, open them from disk
python build.py --dist    # dist/ for the server: pictures as WebP files, the script in app.js (needs Pillow)
```

`index.src.html` is the source, in Russian. The English page is made from it by `i18n_en.py`; the build stops if a
translation no longer matches the source or if any Cyrillic is left on the English page. The command search reads
`actions.json`: `python site/extract_actions.py` (run from the repo root) takes the names and keys from
`src/app/Actions.cpp` and `i18n/ru.json`. Search words: `keywords.json` and `keywords.en.json`.

## Window screenshots

Real captures of the current `build\Moonbow.exe`, taken in hidden `--automation` instances (nothing shows on
screen). The demo films, series and albums are made from stills drawn for the site.

```powershell
node site/shots-tools/make-media.mjs --photos <stills folder>      # Russian library (make-media-en.mjs for English)
powershell -File site/shots-tools/capture.ps1                       # and themes.ps1, capture-instruments.ps1; *-en.ps1
python site/make-pictures.py                                        # shots-raw*/ -> modes*/ (desktop) and modes-m*/ (phone)
```

`shots-raw*/` (the PNGs) are not committed.

## Deploy

```bash
MOONBOW_SSH=user@host MOONBOW_SSH_PORT=2222 MOONBOW_SSH_KEY=~/.ssh/key site/deploy/deploy.sh
```

It builds `dist/` and swaps it onto the server with one rename; the previous site stays as `<root>.old`. The server
block is [deploy/Caddyfile](deploy/Caddyfile): security headers, the 404 page and the optional update mirror at
`/update/` that `src/app/Updater.h` reads when GitHub cannot be reached.
