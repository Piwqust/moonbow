"""Round 5 (owner: do what the critics recommend, re-shoot anything): new real window captures, a varied rhythm
(hero centred with the player peeking, modes split with a big index, palette centred, VS split with a giant number,
themes mirrored with five real looks, close centred), bigger hero type, fuller footer."""
import os, re
here = os.path.dirname(os.path.abspath(__file__))
p = os.path.join(here, 'index.src.html')
s = open(p, encoding='utf-8').read()

def rep(a, b):
    global s
    assert a in s, 'missing: ' + a[:90]
    s = s.replace(a, b, 1)

def cut(start, end, new):
    """replace from the line holding `start` up to (not including) the line holding `end`"""
    global s
    i = s.index(start); i = s.rfind('\n', 0, i) + 1
    j = s.index(end, i); j = s.rfind('\n', 0, j) + 1
    s = s[:i] + new + s[j:]

# ---------- hero: larger type, the player window peeks inside the bow ----------
rep(".hero { position: relative; height: 100vh; min-height: 720px; overflow: hidden; isolation: isolate; display: grid; place-items: center; text-align: center; }",
    ".hero { position: relative; height: 100vh; min-height: 760px; overflow: hidden; isolation: isolate; display: grid; justify-items: center; align-content: start; padding-top: max(15vh, 104px); text-align: center; }")
rep("h1 { margin: 0; font-size: clamp(44px, 4.6vw, 70px); line-height: 1.04; letter-spacing: -0.035em; font-weight: 640; max-width: 19ch; text-wrap: balance;",
    "h1 { margin: 0; font-size: clamp(48px, 6.4vw, 100px); line-height: .98; letter-spacing: -0.045em; font-weight: 650; max-width: 16ch; text-wrap: balance;")
rep(".hero-copy { position: relative; margin-top: 2vh;", ".hero-copy { position: relative; margin-top: 0;")
rep(".hero::after { content: ''; position: absolute; left: 0; right: 0; bottom: 0; height: 180px; z-index: -1;",
    """.peek { position: absolute; left: 50%; bottom: 0; width: min(1080px, 74vw); transform: translate(-50%, 58%); border-radius: 12px; z-index: 0;
    box-shadow: 0 0 0 1px rgba(255,255,255,.1), 0 -20px 120px rgba(170,210,255,.08), 0 40px 120px rgba(0,0,0,.6);
    -webkit-mask: linear-gradient(#000 55%, transparent 92%); mask: linear-gradient(#000 55%, transparent 92%);
    animation: peek 1.4s .5s var(--ease) both; }
  @keyframes peek { from { transform: translate(-50%, 78%); opacity: 0; } to { transform: translate(-50%, 58%); opacity: 1; } }
  .hero::after { content: ''; position: absolute; left: 0; right: 0; bottom: 0; height: 180px; z-index: -1;""")
rep('''      </div>
    </section>


    <section class="modes"''', '''      </div>
      <img class="peek" alt="" src="" data-fb="film" width="1600" height="1027">
    </section>


    <section class="modes"''')

# ---------- modes: a big index on the left, the window pinned on the right ----------
cut("  /* one window, many modes", "  /* Moonbow and VLC */", """  /* one window, many modes: a big index on the left, the window pinned on the right */
  .modes { position: relative; height: 640vh; }
  .modes .stage { position: sticky; top: 0; height: 100vh; display: grid; grid-template-columns: minmax(300px, 30%) 1fr; align-items: center; gap: 48px; padding: 96px 48px 40px; }
  .mside { display: grid; gap: 26px; align-content: center; }
  .mside h2 { font-size: clamp(26px, 2.2vw, 34px); max-width: 15ch; }
  .shot { position: relative; justify-self: end; width: min(100%, calc((100vh - 170px) * 1.558)); aspect-ratio: 1600 / 1027; }
  .shot canvas, .shot img.fb { position: absolute; inset: 0; width: 100%; height: 100%; border-radius: 12px; display: block;
    box-shadow: 0 0 0 1px rgba(255,255,255,.08), 0 40px 120px rgba(0,0,0,.65), 0 0 140px rgba(170,200,255,.06); }
  .shot canvas { opacity: 0; transition: opacity .5s; } .shot canvas.live { opacity: 1; }
  .float { position: absolute; width: 34%; height: auto; border-radius: 10px; box-shadow: 0 0 0 1px rgba(255,255,255,.1), 0 30px 80px rgba(0,0,0,.7);
    opacity: 0; transition: transform .9s var(--ease), opacity .6s var(--ease); pointer-events: none; z-index: 2; }
  .float.l { left: -9%; bottom: -7%; transform: translate(30%, 6%) scale(.92); }
  .float.r { right: 3%; top: -7%; transform: translate(-10%, 20%) scale(.92); }
  .stage[data-mode="colorist"] .float { opacity: 1; transform: none; }
  .mtabs { display: grid; gap: 2px; }
  .mtabs button { position: relative; font: inherit; text-align: left; font-size: clamp(34px, 3.6vw, 58px); font-weight: 620; letter-spacing: -0.04em; line-height: 1.08;
    color: #34353C; background: none; border: 0; padding: 0 0 0 26px; cursor: pointer; transition: color .4s var(--ease), transform .4s var(--ease); }
  .mtabs button::before { content: ''; position: absolute; left: 0; top: 18%; bottom: 18%; width: 3px; border-radius: 2px;
    background: linear-gradient(#BED6FF, #CDF0E2, #FFE3A8, #FFD6BE); transform: scaleY(0); transition: transform .45s var(--ease); }
  .mtabs button:hover { color: #6A6B73; transform: translateX(4px); }
  .mtabs button[aria-selected="true"] { color: var(--ink); }
  .mtabs button[aria-selected="true"]::before { transform: scaleY(1); }
  .mdesc { margin: 0; font-size: 17px; line-height: 1.5; color: var(--muted); min-height: 3em; max-width: 34ch; padding-left: 26px; }

""")
cut('    <section class="modes" id="modes"', '    <section class="try" id="try"', '''    <section class="modes" id="modes" aria-labelledby="h-modes">
      <div class="stage" data-mode="film">
        <div class="mside">
          <h2 id="h-modes">Одно окно, которое перестраивается под файл</h2>
          <div class="mtabs" role="tablist" aria-label="Режимы окна">
            <button type="button" role="tab" data-k="film" data-d="Только кадр, субтитры и полоса управления, которая прячется сама." aria-selected="true">Фильм</button>
            <button type="button" role="tab" data-k="series" data-d="Сезоны по порядку и место, где вы остановились в каждой серии." aria-selected="false">Сериал</button>
            <button type="button" role="tab" data-k="music" data-d="Обложка и текст песни, который идёт строка за строкой вместе с музыкой." aria-selected="false">Музыка</button>
            <button type="button" role="tab" data-k="subtitles" data-d="Субтитры ищутся в OpenSubtitles прямо из плеера, стили не закрывают кадр." aria-selected="false">Субтитры</button>
            <button type="button" role="tab" data-k="colorist" data-d="Ложный цвет поверх кадра, видеоскопы и цветокоррекция в своих окнах." aria-selected="false">Колорист</button>
            <button type="button" role="tab" data-k="library" data-d="Продолжить просмотр, частые папки и всё, что вы добавили недавно." aria-selected="false">Медиатека</button>
          </div>
          <p class="mdesc" aria-live="polite"></p>
        </div>
        <div class="shot">
          <img class="fb" alt="Окно Moonbow: фильм, сериал, музыка, субтитры, колорист и медиатека" src="" data-fb="film" width="1600" height="1027">
          <canvas aria-hidden="true"></canvas>
          <img class="float l" alt="" src="modes/scopes.jpg" data-inline="scopes" width="900" height="627">
          <img class="float r" alt="" src="modes/grade.jpg" data-inline="grade" width="900" height="422">
        </div>
      </div>
    </section>

''')

# ---------- palette: the same show as everywhere else ----------
rep('<span style="display:flex;align-items:center;gap:7px"><svg class="ico" viewBox="0 0 24 24" aria-hidden="true"><path d="M3.5 7.5a2 2 0 0 1 2-2h4l2 2h7a2 2 0 0 1 2 2v8a2 2 0 0 1-2 2h-13a2 2 0 0 1-2-2z"/></svg>Ночной паром</span>',
    '<span style="display:flex;align-items:center;gap:7px"><svg class="ico" viewBox="0 0 24 24" aria-hidden="true"><path d="M3.5 7.5a2 2 0 0 1 2-2h4l2 2h7a2 2 0 0 1 2 2v8a2 2 0 0 1-2 2h-13a2 2 0 0 1-2-2z"/></svg>Дом у моря</span>')
rep('<span class="title">Ночной паром · S01E03</span>', '<span class="title">Дом у моря · S01E04</span>')
rep('<div class="subline" id="subline">Ещё один рейс, и я сойду на берег.</div>', '<div class="subline" id="subline">Шторм обещали к ночи.</div>')
rep(".pal { position: absolute; z-index: 4; right: 5%; top: 8%; width: min(500px, 54%);", ".pal { position: absolute; z-index: 4; right: 4%; top: 7%; width: min(470px, 48%);")

# ---------- VS: a giant number on the left, the ledger on the right ----------
cut("  /* Moonbow and VLC */", "  /* themes */", """  /* Moonbow and VLC: the number on the left, the ledger on the right */
  .vs { min-height: 100vh; padding: 110px 48px 64px; display: grid; grid-template-columns: 1fr 1fr; gap: 64px; align-items: center; max-width: 1360px; margin: 0 auto; }
  .vs h2 { font-size: clamp(26px, 2.2vw, 34px); max-width: 18ch; }
  .big { margin: 18px 0 6px; font-size: clamp(110px, 13vw, 210px); line-height: .86; letter-spacing: -0.06em; font-weight: 650; font-variant-numeric: tabular-nums;
    background: linear-gradient(100deg, #DDE9FF 10%, #CDF0E2 40%, #FFE9B8 70%, #FFD6BE); -webkit-background-clip: text; background-clip: text; color: transparent; }
  .big small { font-size: .32em; letter-spacing: -0.02em; -webkit-text-fill-color: var(--muted); }
  .vs .lead { margin: 0 0 30px; font-size: 17px; line-height: 1.5; color: var(--muted); max-width: 40ch; }
  .race { display: grid; gap: 12px; }
  .lane { display: grid; grid-template-columns: 90px 1fr 64px; align-items: center; gap: 14px; font-size: 15px; color: var(--muted); }
  .lane b { color: var(--ink); font-weight: 560; }
  .lane .bar { height: 8px; border-radius: 4px; background: rgba(255,255,255,.06); overflow: hidden; }
  .lane .bar i { display: block; height: 100%; width: var(--w); border-radius: 4px; background: #4A4B52; transform: scaleX(0); transform-origin: left; transition: transform 1.2s var(--ease); }
  .lane.me .bar i { background: linear-gradient(90deg, #BED6FF, #CDF0E2, #FFE3A8); }
  .lane .t { font-variant-numeric: tabular-nums; text-align: right; color: var(--ink); }
  .race.go .bar i { transform: none; }
  .race.go .lane:nth-child(2) .bar i { transition-duration: 2.4s; } .race.go .lane:nth-child(3) .bar i { transition-duration: 3.4s; }
  .ledger { display: grid; }
  .ledger .lh, .ledger .lr { display: grid; grid-template-columns: 1.3fr 1fr 1fr; gap: 16px; padding: 15px 4px; border-bottom: 1px solid var(--line); font-size: 15.5px; align-items: baseline; }
  .ledger .lh { font-size: 13.5px; color: var(--faint); padding-top: 0; }
  .ledger .lr span:first-child { color: #C9CAD0; }
  .ledger .lr span:nth-child(2) { color: var(--ink); } .ledger .lr span:nth-child(3) { color: var(--muted); }
  .ledger .yes::before { content: ''; display: inline-block; width: 7px; height: 7px; border-radius: 50%; margin-right: 9px; vertical-align: 2px; background: #CDF0E2; box-shadow: 0 0 8px rgba(205,240,226,.6); }
  .ledger .them span:nth-child(3) { color: var(--ink); }
  .ledger .them span:nth-child(3)::before { content: ''; display: inline-block; width: 7px; height: 7px; border-radius: 50%; margin-right: 9px; vertical-align: 2px; background: #FFD6BE; }
  .vs small { display: block; margin-top: 18px; font-size: 13.5px; color: var(--faint); }
  .vs small a { display: inline-block; padding: 6px 0; color: var(--muted); text-decoration: underline; text-underline-offset: 3px; transition: color .2s, text-underline-offset .2s; }
  .vs small a:hover { color: var(--ink); text-underline-offset: 5px; }

""")
cut('    <section class="vs" id="vs"', '    <section class="themes" id="themes"', '''    <section class="vs" id="vs" aria-labelledby="h-vs">
      <div>
        <h2 id="h-vs">Moonbow и VLC на одном компьютере</h2>
        <p class="big">0,42<small> с</small></p>
        <p class="lead">От двойного щелчка до первого кадра фильма 1080p. Замер 21 ноября 2026: Moonbow 0.2.0, VLC 3.0.24, MPC-HC 2.8.5.</p>
        <div class="race" id="race">
          <div class="lane me"><b>Moonbow</b><span class="bar"><i style="--w:17.5%"></i></span><span class="t">0,42 с</span></div>
          <div class="lane"><span>VLC</span><span class="bar"><i style="--w:66%"></i></span><span class="t">1,58 с</span></div>
          <div class="lane"><span>MPC-HC</span><span class="bar"><i style="--w:100%"></i></span><span class="t">2,40 с</span></div>
        </div>
      </div>
      <div>
        <div class="ledger" role="table" aria-label="Moonbow и VLC без плагинов">
          <div class="lh" role="row"><span role="columnheader">Без плагинов, на 1 декабря 2026</span><span role="columnheader">Moonbow</span><span role="columnheader">VLC 3.0.24</span></div>
          <div class="lr" role="row"><span role="cell">Торрент и magnet-ссылка</span><span role="cell" class="yes">играет сразу</span><span role="cell">сторонний плагин</span></div>
          <div class="lr" role="row"><span role="cell">Сериалы по сезонам</span><span role="cell" class="yes">есть</span><span role="cell">нет</span></div>
          <div class="lr" role="row"><span role="cell">Синхронные тексты песен</span><span role="cell" class="yes">есть</span><span role="cell">нет</span></div>
          <div class="lr" role="row"><span role="cell">Видеоскопы и EBU R128</span><span role="cell" class="yes">есть</span><span role="cell">нет</span></div>
          <div class="lr" role="row"><span role="cell">Любая команда по Ctrl+K</span><span role="cell" class="yes">есть</span><span role="cell">нет</span></div>
          <div class="lr them" role="row"><span role="cell">Память без открытого файла</span><span role="cell">105 МБ</span><span role="cell">15 МБ</span></div>
          <div class="lr them" role="row"><span role="cell">Платформы</span><span role="cell">только Windows</span><span role="cell">Windows, macOS, Linux</span></div>
        </div>
        <small>Нашли ошибку в сравнении? <a href="https://github.com/Piwqust/moonbow/issues">Напишите в Issues</a>, поправим.</small>
      </div>
    </section>

''')

# ---------- themes: the window on the left, five real looks on the right ----------
cut("  /* themes */", "  /* close: moonlight on water */", """  /* themes: window left, the five looks right */
  .themes { min-height: 100vh; padding: 100px 48px 48px; display: grid; grid-template-columns: 1fr minmax(300px, 28%); gap: 56px; align-items: center; }
  .themes .shot { justify-self: start; cursor: pointer; width: min(100%, calc((100vh - 170px) * 1.558)); }
  .themes h2 { font-size: clamp(26px, 2.2vw, 34px); }
  .themes p { margin: 12px 0 22px; font-size: 17px; line-height: 1.5; color: var(--muted); max-width: 32ch; }
  .looks { display: grid; gap: 4px; }
  .looks button { display: grid; grid-template-columns: 34px 1fr; align-items: center; gap: 14px; text-align: left; font: inherit; font-size: 17px; color: var(--muted);
    background: none; border: 0; border-radius: 10px; padding: 10px 12px; cursor: pointer; transition: color .2s, background .25s, transform .25s var(--ease); }
  .looks button:hover { color: var(--ink); background: rgba(255,255,255,.05); transform: translateX(4px); }
  .looks button[aria-pressed="true"] { color: var(--ink); background: rgba(255,255,255,.08); }
  .sw { width: 34px; height: 34px; border-radius: 9px; background: var(--a); box-shadow: inset 0 0 0 1px rgba(255,255,255,.18); position: relative; overflow: hidden; }
  .sw::after { content: ''; position: absolute; right: 5px; bottom: 5px; width: 12px; height: 12px; border-radius: 50%; background: var(--b); }

""")
cut('    <section class="themes" id="themes"', '    <section class="close" id="get"', '''    <section class="themes" id="themes" aria-labelledby="h-themes">
      <div class="shot">
        <img class="fb" alt="Медиатека Moonbow в пяти оформлениях" src="" data-fb="library" width="1600" height="1027">
        <canvas aria-hidden="true"></canvas>
      </div>
      <div>
        <h2 id="h-themes">Пять оформлений</h2>
        <p>Цвета и скругления меняются сразу во всех окнах. Щёлкните по окну или по названию.</p>
        <div class="looks" role="group" aria-label="Оформление окна">
          <button type="button" data-k="library" aria-pressed="true"><span class="sw" style="--a:#16171C;--b:#EDEDF0"></span>Тёмное</button>
          <button type="button" data-k="light" aria-pressed="false"><span class="sw" style="--a:#F3F2EF;--b:#16171C"></span>Светлое</button>
          <button type="button" data-k="oled" aria-pressed="false"><span class="sw" style="--a:#000000;--b:#FFFFFF"></span>Чёрный OLED</button>
          <button type="button" data-k="contrast" aria-pressed="false"><span class="sw" style="--a:#000000;--b:#FFD60A"></span>Высокий контраст</button>
          <button type="button" data-k="sepia" aria-pressed="false"><span class="sw" style="--a:#F4ECD8;--b:#7A4E22"></span>Сепия</button>
        </div>
      </div>
    </section>

''')

# ---------- footer ----------
rep('''  <footer><span>Moonbow · бесплатно, GPL-3.0 · Windows 10 и 11</span>
    <nav class="flinks" aria-label="Ссылки"><a href="https://github.com/Piwqust/moonbow/releases">Все версии</a><a href="https://github.com/Piwqust/moonbow/issues">Сообщить об ошибке</a><a href="https://github.com/Piwqust/moonbow">Исходный код на GitHub</a></nav></footer>''',
'''  <footer>
    <div class="fbrand"><img src="logo.png" alt="" width="34" height="34"><div><b>Moonbow</b><span>Плеер для Windows 10 и 11. Бесплатно, GPL-3.0.</span></div></div>
    <nav class="fcol" aria-label="Скачать"><b>Скачать</b><a href="https://github.com/Piwqust/moonbow/releases/latest">Последняя версия</a><a href="https://github.com/Piwqust/moonbow/releases">Все версии</a><a href="https://github.com/Piwqust/moonbow/tree/main/bucket">Scoop</a></nav>
    <nav class="fcol" aria-label="Проект"><b>Проект</b><a href="https://github.com/Piwqust/moonbow">Исходный код</a><a href="https://github.com/Piwqust/moonbow/issues">Сообщить об ошибке</a><a href="https://github.com/Piwqust/moonbow/blob/main/LICENSE">Лицензия GPL-3.0</a></nav>
  </footer>''')
rep("  footer { display: flex; justify-content: space-between; padding: 22px 32px; font-size: 13.5px; color: var(--faint); border-top: 1px solid var(--line); }",
    """  footer { display: grid; grid-template-columns: 2fr 1fr 1fr; gap: 32px; padding: 48px 48px 56px; font-size: 14.5px; color: var(--faint); border-top: 1px solid var(--line); }
  .fbrand { display: flex; gap: 14px; align-items: flex-start; } .fbrand img { border-radius: 9px; }
  .fbrand b { display: block; color: var(--ink); font-size: 17px; font-weight: 620; margin-bottom: 4px; }
  .fcol { display: grid; gap: 10px; align-content: start; } .fcol b { color: var(--ink); font-weight: 560; margin-bottom: 4px; }""")

# ---------- phone: everything single-column and centred again ----------
rep("    .modes { height: 520vh; }", """    .modes { height: 520vh; }
    .hero { padding-top: 96px; }
    .peek { width: calc(100vw - 32px); transform: translate(-50%, 40%); animation: none; }
    .modes .stage { grid-template-columns: 1fr; align-content: center; justify-items: center; text-align: center; }
    .mside { justify-items: center; gap: 12px; } .mside h2 { font-size: 26px; }
    .mtabs { display: flex; gap: 4px; padding: 4px; border: 1px solid var(--line); border-radius: 12px; }
    .mtabs button { font-size: 14px; font-weight: 500; letter-spacing: 0; padding: 10px 12px; color: var(--muted); border-radius: 8px; line-height: 1.2; }
    .mtabs button::before { display: none; }
    .mtabs button[aria-selected="true"] { color: #0B0C10; background: #F3F3F5; }
    .mtabs button:hover { transform: none; }
    .mdesc { padding-left: 0; min-height: 0; }
    .shot { justify-self: center; }
    .vs { grid-template-columns: 1fr; gap: 36px; padding: 72px 16px 40px; }
    .ledger .lh, .ledger .lr { grid-template-columns: 1.2fr 1fr 1fr; gap: 8px; font-size: 14px; }
    .themes { grid-template-columns: 1fr; gap: 24px; padding: 72px 16px 32px; }
    .themes .shot { justify-self: center; }
    .looks { grid-template-columns: 1fr 1fr; }
    footer { grid-template-columns: 1fr; gap: 24px; padding: 32px 16px; }""")
for dead in ["    .vs { min-height: 0; padding: 72px 16px 40px; gap: 28px; }\n",
             "    .lane { grid-template-columns: 84px 1fr 56px; gap: 10px; font-size: 14px; }\n",
             "    .cmp { font-size: 14px; } .cmp th, .cmp td { padding: 10px 6px; } .cmp thead th:first-child { font-size: 12px; }\n",
             "    .themes { padding: 72px 16px 32px; }\n",
             "    footer { flex-direction: column; gap: 6px; padding: 20px 16px; }\n"]:
    s = s.replace(dead, '', 1)
s = s.replace('<a href="#modes">Интерфейс</a><a href="#try">Поиск команд</a><a href="#vs">Сравнение с VLC</a><a href="#themes">Темы</a>',
              '<a href="#modes">Интерфейс</a><a href="#try">Поиск команд</a><a href="#vs">Сравнение с VLC</a><a href="#themes">Оформления</a>')
open(p, 'w', encoding='utf-8').write(s)

# ---------- sections.js: the themes block handles any number of looks ----------
j = os.path.join(here, 'sections.js')
t = open(j, encoding='utf-8').read()
a = t.index('/* ---------- section: themes'); b = t.index('/* ---------- closing:')
t = t[:a] + '''/* ---------- section: looks, a round wipe of moonlight from where you click ---------- */
(() => {
  const sec = document.getElementById('themes'); if (!sec) return;
  const cv = sec.querySelector('canvas'), btns = [...sec.querySelectorAll('.looks button')], fb = sec.querySelector('img.fb');
  const keys = btns.map(b => b.dataset.k);
  const m = Morph(cv, keys.map(k => IMAGES[k]), 1);
  let cur = 0, anim = null;
  const go = (to, c) => {
    if (to === cur && !anim) return;
    btns.forEach((b, j) => b.setAttribute('aria-pressed', j === to));
    if (!m.ready || reduce) { cur = to; m.from = m.to = to; m.t = 0; fb.src = IMAGES[keys[to]]; return; }
    m.from = cur; m.to = to; m.c = c || [.5, .5]; anim = { start: performance.now() }; cur = to;
  };
  btns.forEach((b, j) => b.addEventListener('click', () => go(j)));
  cv.parentElement.addEventListener('click', e => {
    const r = cv.getBoundingClientRect();
    go((cur + 1) % keys.length, [(e.clientX - r.left) / r.width, 1 - (e.clientY - r.top) / r.height]);
  });
  let vis = false, shown = false;
  new IntersectionObserver(e => { vis = e[0].isIntersecting; if (vis && !shown && !reduce) { shown = true; setTimeout(() => go(1, [.2, .8]), 900); } }, { threshold: .5 }).observe(cv);
  Clock.add((T, now) => {
    if (!vis) return;
    if (anim) { const k = Math.min(1, (now - anim.start) / 1300); m.t = 1 - Math.pow(1 - k, 3); if (k >= 1) { anim = null; m.from = m.to = cur; m.t = 0; } }
    m.draw && m.draw(T);
  });
})();

''' + t[b:]
open(j, 'w', encoding='utf-8').write(t)
print('patched')
