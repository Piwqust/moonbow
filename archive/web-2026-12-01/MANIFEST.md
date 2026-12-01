# Архив: сайт, GitHub и позиционирование (1 декабря 2026)

Заход этого дня владелец отверг («вообще не то») и попросил начать с чистого листа. Всё, из чего
состояло публичное лицо Moonbow, лежит в этой папке. Ничего не удалено, на GitHub ничего не отправлено
(`main` по-прежнему впереди `origin/main`, как и до этого дня).

## Что где лежит

| Папка | Что это | Откуда |
|---|---|---|
| `site/` | Незаконченный новый сайт «Плеер, который умеет всё» (Astro, WebGL) и вся обвязка: `package.json`, `scripts/`, `deploy/Caddyfile`, `tools/` | корневая `site/` |
| `site-live-2026-11/` | Сайт «Восемь кадров», который был на moonbow.angleford.co до этого дня: `src/`, `DESIGN.md`, `README.md` | `site/src` и т. д. (в начале дня), потом `archive/site-2026-11` |
| `github/` | `README.md`, `README.ru.md`, `docs/images/` (баннеры, карточки, графики, картинка для соцсетей) | корень репозитория |
| `positioning/` | Предложение от 28.11 (варианты первого экрана A/B/C), правила «фотофиниша», лаборатория фотофиниша | `design/explorations/`, `design/lab/photofinish/` |

Старше этого дня: `archive/site-2026-10/` (сайт октября) лежит где лежал.

## Что в `site/` стоит взять с собой

- `deploy/Caddyfile`: кроме сайта там блок `/update/*`, из которого плеер берёт обновления, когда GitHub
  недоступен (`src/app/Updater.h`, `.github/workflows/release.yml`). В новый сайт его надо перенести.
- `src/assets/shots/`: настоящие снимки окон Moonbow из ветки `main`: `scopes`, `grade`, `falsecolor`,
  `meters`, `torrent` и старые (библиотека, плеер, субтитры, настройки). Колорист и торренты в релиз 0.4.0
  ещё не входят.
- `tools/shots/`: скрипты, которые снимают окна плеера в скрытых тестовых экземплярах (`capture.ps1`,
  `capture-instruments.ps1`, `make-media.mjs`, `make-instruments.mjs`), `tools/demo-track.mjs` (демо-трек в
  WAV), `tools/photofinish.mjs` (полосы фотофиниша из лаборатории).
- `src/data/site.ts`: проверенные на 1.12.2026 факты о VLC 3.0.24 и MPC-HC 2.8.5 (раздел `compare`),
  замеры скорости (`race`, из `qa/perf/compare`, Moonbow 0.2.0), честные «где Moonbow уступает».
- `src/client/spectrum/`, `src/client/sound/`: движок, который раскладывал кадр на вейвформу, парад,
  вектороскоп и CIE по формулам из `Scopes.cpp` и `moonbow-grade.glsl`, и измеритель громкости (порт
  `Loudness.h`; на демо-треке сошёлся с ffmpeg: −13,4 LUFS, LRA 1,6).
- Кадр с лунной радугой взят из приложения: `res/images/subtitle-frame.jpg` (в orvey есть оригинал 1680×944).

## Что в репозитории теперь ссылается на ушедшие пути (не исправлено, чтобы лист был чистым)

- `.github/workflows/moonbow-ci.yml`: задача «Website» (`working-directory: site`) и
  `.github/dependabot.yml` (`/site`) будут красными, пока нет новой папки `site/`.
- `CONTRIBUTING.md` ссылается на `README.md#reporting-a-problem`.
- `THIRD_PARTY_NOTICES.md`: раздел про сайт (`site/`).
- `.claude/launch.json`: запись `photofinish` (лаборатория лежит в `positioning/lab-photofinish`).

## Как вернуть часть

```powershell
git mv archive/web-2026-12-01/github/README.md README.md
git mv archive/web-2026-12-01/github/README.ru.md README.ru.md
git mv archive/web-2026-12-01/github/docs/images docs/images
git mv archive/web-2026-12-01/site site
git mv archive/web-2026-12-01/positioning/lab-photofinish design/lab/photofinish
```

## Что пробовали в этот день

Позиционирование «Плеер, который умеет всё» и идея «Весь спектр»: кадр с лунной радугой разлетается в
приборы колориста. Были готовы движок и сцена, стол колориста, стойка звука, полосы фотофиниша, лист
сравнения, вопросы и финал, но не собраны в одну страницу и не проверены; внутренние страницы и README
не начаты. Что именно не понравилось, владелец не назвал.
