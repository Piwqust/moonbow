"""awwwards QA pass 2, from the critic (6.55): nav backdrop, phone crops, spacing, moonbow hovers, a VLC comparison
that proves the headline, subtitles mode in place of the placeholder torrent screen, finer water glitter."""
import os
here = os.path.dirname(os.path.abspath(__file__))
p = os.path.join(here, 'index.src.html')
s = open(p, encoding='utf-8').read()

def rep(a, b):
    global s
    assert a in s, 'missing: ' + a[:80]
    s = s.replace(a, b, 1)

# 1. the nav gets a backdrop once the page moves
rep("padding: 16px 32px; background: linear-gradient(rgba(7,8,11,.9), rgba(7,8,11,0)); }",
    """padding: 16px 32px; background: linear-gradient(rgba(7,8,11,.9), rgba(7,8,11,0)); transition: background .3s, box-shadow .3s; }
  .nav.solid { background: rgba(7,8,11,.78); backdrop-filter: blur(16px); -webkit-backdrop-filter: blur(16px); box-shadow: 0 1px 0 var(--line); }""")

# 3. spacing under the nav in the pinned stage
rep(".modes .stage { position: sticky; top: 0; height: 100vh; display: grid; justify-items: center; align-content: center; gap: 20px; padding: 76px 24px 24px; text-align: center; }",
    ".modes .stage { position: sticky; top: 0; height: 100vh; display: grid; justify-items: center; align-content: center; gap: 20px; padding: 110px 24px 24px; text-align: center; }")
rep(".shot { position: relative; height: calc(100vh - 290px); max-height: 640px;", ".shot { position: relative; height: calc(100vh - 320px); max-height: 620px;")

# 4. hovers in the site's own light: an iridescent rim on the CTA, a spectrum line under tabs, drawn underline on GitHub
rep("  .btn.ghost { background: transparent;",
    """  .btn.lg::before { content: ''; position: absolute; inset: 0; border-radius: inherit; padding: 1.5px; pointer-events: none;
    background: linear-gradient(110deg, #FFD6BE, #CDF0E2, #BED6FF, #FFD6BE); background-size: 200% 100%;
    -webkit-mask: linear-gradient(#000 0 0) content-box, linear-gradient(#000 0 0); -webkit-mask-composite: xor; mask-composite: exclude;
    opacity: 0; transition: opacity .3s; }
  .btn.lg:hover::before { opacity: 1; animation: rim 1.6s linear infinite; }
  @keyframes rim { to { background-position: -200% 0; } }
  .btn.ghost { background: transparent;""")
rep(".mtabs button { transition: color .2s, background .25s, transform .2s var(--ease); }",
    """.mtabs button { position: relative; transition: color .2s, background .25s, transform .2s var(--ease); }
  .mtabs button::after { content: ''; position: absolute; left: 14px; right: 14px; bottom: 3px; height: 2px; border-radius: 1px;
    background: linear-gradient(90deg, #BED6FF, #CDF0E2, #FFE3A8, #FFD6BE); transform: scaleX(0); transition: transform .3s var(--ease); }
  .mtabs button:hover::after { transform: scaleX(1); }
  .mtabs button[aria-selected="true"]::after { display: none; }""")
rep(".gh:hover { color: var(--ink); }",
    """.gh { position: relative; }
  .gh::after { content: ''; position: absolute; left: 12px; right: 12px; bottom: 4px; height: 1px; background: currentColor; transform: scaleX(0); transform-origin: left; transition: transform .3s var(--ease); }
  .gh:hover { color: var(--ink); } .gh:hover::after { transform: scaleX(1); }""")

# 5. the comparison section
CSS_VS = """
  /* Moonbow and VLC */
  .vs { min-height: 100vh; padding: 110px 24px 64px; display: grid; justify-items: center; align-content: center; gap: 40px; text-align: center; }
  .vs p.lead { margin: 14px auto 0; font-size: 18px; line-height: 1.5; color: var(--muted); max-width: 54ch; }
  .race { width: min(860px, 100%); display: grid; gap: 14px; text-align: left; }
  .lane { display: grid; grid-template-columns: 150px 1fr 70px; align-items: center; gap: 16px; font-size: 15px; color: var(--muted); }
  .lane b { color: var(--ink); font-weight: 560; }
  .lane .bar { height: 10px; border-radius: 5px; background: rgba(255,255,255,.06); overflow: hidden; }
  .lane .bar i { display: block; height: 100%; width: var(--w); border-radius: 5px; background: #4A4B52; transform: scaleX(0); transform-origin: left; transition: transform 1.2s var(--ease); }
  .lane.me .bar i { background: linear-gradient(90deg, #BED6FF, #CDF0E2, #FFE3A8); }
  .lane .t { font-variant-numeric: tabular-nums; text-align: right; color: var(--ink); }
  .race.go .bar i { transform: none; }
  .race.go .lane:nth-child(2) .bar i { transition-duration: 2.4s; } .race.go .lane:nth-child(3) .bar i { transition-duration: 3.4s; }
  .cmp { width: min(860px, 100%); border-collapse: collapse; font-size: 15.5px; text-align: left; }
  .cmp th, .cmp td { padding: 12px 14px; border-bottom: 1px solid var(--line); }
  .cmp thead th { font-weight: 560; color: var(--muted); font-size: 14px; }
  .cmp td:nth-child(2) { color: var(--ink); } .cmp td:nth-child(3) { color: var(--muted); }
  .cmp .yes::before { content: ''; display: inline-block; width: 7px; height: 7px; border-radius: 50%; margin-right: 9px; vertical-align: 2px; background: #CDF0E2; box-shadow: 0 0 8px rgba(205,240,226,.6); }
  .cmp tr.them td:nth-child(3) { color: var(--ink); }
  .vs small { font-size: 13.5px; color: var(--faint); }
  .vs small a { color: var(--muted); text-decoration: underline; text-underline-offset: 3px; }
"""
rep("  /* themes */", CSS_VS + "\n  /* themes */")

VS = '''
    <section class="vs" id="vs" aria-labelledby="h-vs">
      <div>
        <h2 id="h-vs">Moonbow и VLC на одном компьютере</h2>
        <p class="lead">Время от двойного щелчка до первого кадра фильма 1080p. Замер 21 ноября 2026: Moonbow 0.2.0, VLC 3.0.24, MPC-HC 2.8.5.</p>
      </div>
      <div class="race" id="race">
        <div class="lane me"><b>Moonbow</b><span class="bar"><i style="--w:17.5%"></i></span><span class="t">0,42 с</span></div>
        <div class="lane"><span>VLC</span><span class="bar"><i style="--w:66%"></i></span><span class="t">1,58 с</span></div>
        <div class="lane"><span>MPC-HC</span><span class="bar"><i style="--w:100%"></i></span><span class="t">2,40 с</span></div>
      </div>
      <table class="cmp">
        <thead><tr><th>Без плагинов, на 1 декабря 2026</th><th>Moonbow</th><th>VLC 3.0.24</th></tr></thead>
        <tbody>
          <tr><td>Торрент и magnet-ссылка</td><td class="yes">играет сразу</td><td>сторонний плагин</td></tr>
          <tr><td>Сериалы по сезонам, «продолжить»</td><td class="yes">есть</td><td>нет</td></tr>
          <tr><td>Синхронные тексты песен</td><td class="yes">есть</td><td>нет</td></tr>
          <tr><td>Видеоскопы и громкость EBU R128</td><td class="yes">есть</td><td>нет</td></tr>
          <tr><td>Любая команда по Ctrl+K</td><td class="yes">есть</td><td>нет</td></tr>
          <tr class="them"><td>Память без открытого файла</td><td>105 МБ</td><td>15 МБ</td></tr>
          <tr class="them"><td>Платформы</td><td>только Windows</td><td>Windows, macOS, Linux и другие</td></tr>
        </tbody>
      </table>
      <small>Нашли ошибку в сравнении? <a href="https://github.com/Piwqust/moonbow/issues">Напишите в Issues</a>, поправим.</small>
    </section>
'''
rep('    <section class="themes" id="themes"', VS + '\n    <section class="themes" id="themes"')
rep('<a href="#modes">Интерфейс</a><a href="#try">Поиск команд</a><a href="#themes">Темы</a><a href="#get">Скачать</a>',
    '<a href="#modes">Интерфейс</a><a href="#try">Поиск команд</a><a href="#vs">Сравнение с VLC</a><a href="#themes">Темы</a>')

# 6. subtitles mode instead of the placeholder torrent screen
rep('<button type="button" role="tab" data-k="torrent" data-d="Magnet-ссылка играет сразу, без торрент-клиента и без записи на диск." aria-selected="false">Торренты</button>',
    '<button type="button" role="tab" data-k="subtitles" data-d="Субтитры ищутся в OpenSubtitles прямо из плеера, стили не закрывают кадр." aria-selected="false">Субтитры</button>')

# 2. phone: the window shown at a readable crop, tabs in one scrolling row; fewer voids
rep("    .shot, .themes .shot { height: auto; width: calc(100vw - 32px); max-height: none; }",
    """    .shot, .themes .shot { height: auto; width: calc(100vw - 32px); max-height: none; aspect-ratio: 4 / 5; overflow: hidden; border-radius: 12px;
      box-shadow: 0 0 0 1px rgba(255,255,255,.08), 0 30px 80px rgba(0,0,0,.6); }
    .shot canvas, .shot img.fb { inset: auto; width: 255%; height: auto; aspect-ratio: 1600 / 1027; left: -48%; top: 0; border-radius: 0; box-shadow: none; object-fit: cover; }
    .themes { min-height: 0; }
    .vs { min-height: 0; padding: 72px 16px 40px; gap: 28px; }
    .lane { grid-template-columns: 84px 1fr 56px; gap: 10px; font-size: 14px; }
    .cmp { font-size: 14px; } .cmp th, .cmp td { padding: 10px 6px; } .cmp thead th:first-child { font-size: 12px; }""")
rep("    .mtabs { flex-wrap: wrap; justify-content: center; }",
    "    .mtabs { flex-wrap: nowrap; justify-content: flex-start; max-width: calc(100vw - 32px); overflow-x: auto; scrollbar-width: none; }\n    .mtabs button { flex: none; }")
open(p, 'w', encoding='utf-8').write(s)

j = os.path.join(here, 'sections.js')
t = open(j, encoding='utf-8').read()
for a, b in [
    # 7. glitter cells stay small near the viewer
    ("float sp=n(q*vec2(9.,46.)+vec2(T*.4,-T*1.6));", "float sp=n(q*vec2(26.,120.)+vec2(T*.4,-T*1.6));"),
    ("float glit=smoothstep(.78,.97,sp*.6+rip*.55)*path;", "float glit=smoothstep(.8,.97,sp*.62+rip*.5)*path*smoothstep(1.,.55,depth);"),
    ("/* no-GL and the first frame:", """/* the nav takes a backdrop once the page moves; the race runs once when it comes into view */
(() => {
  const nav = document.querySelector('.nav');
  Clock.add(() => nav.classList.toggle('solid', scrollY > 40));
  const race = document.getElementById('race');
  if (race) new IntersectionObserver((e, o) => { if (e[0].isIntersecting) { race.classList.add('go'); o.disconnect(); } }, { threshold: .5 }).observe(race);
})();

/* no-GL and the first frame:"""),
]:
    assert a in t, a[:60]; t = t.replace(a, b, 1)
open(j, 'w', encoding='utf-8').write(t)
print('patched')
