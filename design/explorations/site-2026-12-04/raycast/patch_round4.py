"""Round 4: the owner wants the interface first (its modes, themes, motion) and more shaders like the hero."""
import os
here = os.path.dirname(os.path.abspath(__file__))
p = os.path.join(here, 'index.src.html')
s = open(p, encoding='utf-8').read()

def rep(a, b):
    global s
    assert a in s, 'missing: ' + a[:80]
    s = s.replace(a, b, 1)

# nav points at the new sections
rep('<a href="#try">Возможности</a><a href="#try">Скорость</a><a href="#try">Сравнение с VLC</a><a href="#try">Вопросы</a>',
    '<a href="#modes">Интерфейс</a><a href="#try">Поиск команд</a><a href="#themes">Темы</a><a href="#get">Скачать</a>')

CSS = """
  /* one window, many modes: a pinned stage the scroll moves through */
  .modes { position: relative; height: 620vh; }
  .modes .stage { position: sticky; top: 0; height: 100vh; display: grid; justify-items: center; align-content: center; gap: 20px; padding: 76px 24px 24px; text-align: center; }
  .shot { position: relative; height: calc(100vh - 290px); max-height: 640px; aspect-ratio: 1600 / 1027; }
  .shot canvas, .shot img.fb { position: absolute; inset: 0; width: 100%; height: 100%; border-radius: 12px; display: block;
    box-shadow: 0 0 0 1px rgba(255,255,255,.08), 0 40px 120px rgba(0,0,0,.65), 0 0 140px rgba(170,200,255,.06); }
  .shot canvas { opacity: 0; transition: opacity .5s; } .shot canvas.live { opacity: 1; }
  .float { position: absolute; width: 40%; border-radius: 10px; box-shadow: 0 0 0 1px rgba(255,255,255,.1), 0 30px 80px rgba(0,0,0,.7);
    opacity: 0; transition: transform .9s var(--ease), opacity .6s var(--ease); pointer-events: none; z-index: 2; }
  .float.l { left: -14%; bottom: 6%; transform: translate(30%, 6%) scale(.92); }
  .float.r { right: -14%; top: 8%; transform: translate(-30%, -6%) scale(.92); }
  .stage[data-mode="colorist"] .float { opacity: 1; transform: none; }
  .mtabs { display: flex; gap: 4px; padding: 4px; border: 1px solid var(--line); border-radius: 12px; background: rgba(255,255,255,.02); }
  .mtabs button { font: inherit; font-size: 14.5px; color: var(--muted); background: none; border: 0; padding: 8px 14px; border-radius: 8px; cursor: pointer; transition: color .2s, background .25s; }
  .mtabs button:hover { color: var(--ink); background: rgba(255,255,255,.05); }
  .mtabs button[aria-selected="true"] { color: #0B0C10; background: #F3F3F5; }
  .mdesc { margin: 0; font-size: 16.5px; color: var(--muted); min-height: 1.5em; }

  /* themes */
  .themes { min-height: 100vh; padding: 96px 24px 40px; display: grid; justify-items: center; align-content: center; gap: 22px; text-align: center; }
  .themes p { margin: 12px auto 0; font-size: 18px; line-height: 1.5; color: var(--muted); max-width: 48ch; }
  .themes .shot { cursor: pointer; height: calc(100vh - 330px); }
  .seg { display: inline-flex; gap: 4px; padding: 4px; border: 1px solid var(--line); border-radius: 12px; }
  .seg button { font: inherit; font-size: 14.5px; color: var(--muted); background: none; border: 0; padding: 8px 16px; border-radius: 8px; cursor: pointer; transition: color .2s, background .25s; }
  .seg button:hover { color: var(--ink); background: rgba(255,255,255,.05); }
  .seg button[aria-pressed="true"] { color: #0B0C10; background: #F3F3F5; }

  /* close: moonlight on water */
  .close { position: relative; height: 100vh; min-height: 680px; overflow: hidden; isolation: isolate; display: grid; place-items: center; text-align: center; }
  #water { position: absolute; inset: 0; width: 100%; height: 100%; z-index: -1; }
  .close .inner { position: relative; display: grid; justify-items: center; gap: 20px; margin-top: -14vh; }
  .close .inner::before { content: ''; position: absolute; inset: -60px -140px; z-index: -1; background: radial-gradient(closest-side, rgba(7,8,11,.8), rgba(7,8,11,0)); }
  .close h2 { font-size: clamp(44px, 4.6vw, 70px); letter-spacing: -0.035em; }
  .close p { margin: 0; font-size: 19px; color: #D9D9DE; }
  footer { display: flex; justify-content: space-between; padding: 22px 32px; font-size: 13.5px; color: var(--faint); border-top: 1px solid var(--line); }
  footer a { color: var(--muted); transition: color .2s; } footer a:hover { color: var(--ink); }
  @media (prefers-reduced-motion: reduce) { .modes { height: auto; } .modes .stage { position: relative; height: auto; min-height: 100vh; } }
"""
rep("  @media (prefers-reduced-motion: reduce) { [data-enter]", CSS + "  @media (prefers-reduced-motion: reduce) { [data-enter]")

TABS = [
    ('library', 'Медиатека', 'Продолжить просмотр, частые папки и всё, что вы добавили недавно.'),
    ('film', 'Фильм', 'Только кадр, субтитры и полоса управления, которая прячется сама.'),
    ('series', 'Сериал', 'Сезоны по порядку и место, где вы остановились в каждой серии.'),
    ('music', 'Музыка', 'Обложка и текст песни, который идёт строка за строкой вместе с музыкой.'),
    ('colorist', 'Колорист', 'Ложный цвет поверх кадра, видеоскопы и цветокоррекция в своих окнах.'),
    ('torrent', 'Торренты', 'Magnet-ссылка играет сразу, без торрент-клиента и без записи на диск.'),
]
tabs = ''.join(f'<button type="button" role="tab" data-k="{k}" data-d="{d}" aria-selected="false">{n}</button>' for k, n, d in TABS)
MODES = f'''
    <section class="modes" id="modes" aria-labelledby="h-modes">
      <div class="stage" data-mode="library">
        <h2 id="h-modes">Одно окно, которое перестраивается под файл</h2>
        <div class="shot">
          <img class="fb" alt="Окно Moonbow: медиатека, фильм, сериал, музыка, колорист и торренты" src="">
          <canvas aria-hidden="true"></canvas>
          <img class="float l" alt="" src="modes/scopes.jpg" data-inline="scopes">
          <img class="float r" alt="" src="modes/grade.jpg" data-inline="grade">
        </div>
        <div class="mtabs" role="tablist" aria-label="Режимы окна">{tabs}</div>
        <p class="mdesc" aria-live="polite"></p>
      </div>
    </section>
'''
rep('    <section class="try" id="try"', MODES + '\n    <section class="try" id="try"')

THEMES_CLOSE = '''
    <section class="themes" id="themes" aria-labelledby="h-themes">
      <div>
        <h2 id="h-themes">Тёмная и светлая тема</h2>
        <p>Щёлкните по окну, чтобы сменить тему. В настройках есть ещё три оформления: чёрный OLED, контрастное и сепия.</p>
      </div>
      <div class="shot">
        <img class="fb" alt="Медиатека Moonbow в тёмной и светлой теме" src="">
        <canvas aria-hidden="true"></canvas>
      </div>
      <div class="seg" role="group" aria-label="Тема окна"><button type="button" aria-pressed="true">Тёмная</button><button type="button" aria-pressed="false">Светлая</button></div>
    </section>

    <section class="close" id="get" aria-labelledby="h-get">
      <canvas id="water" aria-hidden="true"></canvas>
      <div class="inner">
        <h2 id="h-get">Скачайте Moonbow</h2>
        <p>Бесплатно и с открытым кодом. Без рекламы, телеметрии и учётной записи.</p>
        <a class="btn lg" href="https://github.com/Piwqust/moonbow/releases/latest"><svg viewBox="0 0 16 16" aria-hidden="true"><path fill="currentColor" d="M0 2.2 6.5 1.3v6.2H0zm7.3-1L16 0v7.5H7.3zM0 8.3h6.5v6.3L0 13.7zm7.3 0H16V16l-8.7-1.2z"/></svg>Скачать для Windows</a>
      </div>
    </section>
  </main>
  <footer><span>Moonbow · GPL-3.0</span><a href="https://github.com/Piwqust/moonbow">Исходный код на GitHub</a></footer>
'''
rep('  </main>\n', THEMES_CLOSE)

# one clock for every animated thing on the page
rep('<script>\nconst ACTIONS = /*ACTIONS*/[];',
    '''<script>
const ACTIONS = /*ACTIONS*/[];
const IMAGES = /*IMAGES*/{};
const Clock = (() => { const fns = new Set(), t0 = performance.now();
  const tick = now => { const T = (now - t0) / 1000; fns.forEach(f => f(T, now)); requestAnimationFrame(tick); };
  requestAnimationFrame(tick); return { add: f => fns.add(f) }; })();''')
rep("  const loop = now => { if (visible && !document.hidden) draw(now); requestAnimationFrame(loop); };\n  requestAnimationFrame(loop);",
    "  Clock.add((T, now) => { if (visible && !document.hidden) draw(now); });")
rep("</script>\n</body>", "/*SECTIONS_JS*/\n</script>\n</body>")
open(p, 'w', encoding='utf-8').write(s)
print('patched')
