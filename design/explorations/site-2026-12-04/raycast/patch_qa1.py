"""awwwards QA pass 1: phone layout, no-GL fallbacks, LCP, hover treatments, axe findings, tap target, phone GPU load."""
import os
here = os.path.dirname(os.path.abspath(__file__))
p = os.path.join(here, 'index.src.html')
s = open(p, encoding='utf-8').read()

def rep(a, b):
    global s
    assert a in s, 'missing: ' + a[:80]
    s = s.replace(a, b, 1)

# LCP: the h1 enters by moving only; an opacity-0 start kept it out of LCP until the fade ended
rep("@keyframes enter { to { opacity: 1; transform: none; filter: none; } }",
    """@keyframes enter { to { opacity: 1; transform: none; filter: none; } }
  h1[data-enter] { opacity: 1; filter: none; animation: rise 1s var(--ease) forwards; }
  @keyframes rise { from { transform: translateY(16px); } to { transform: none; } }""")

# hover: nav links draw an underline, the brand mark turns, tabs and the chip lift
rep(".nav .links a:hover { color: var(--ink); background: rgba(255,255,255,.05); }",
    """.nav .links a { position: relative; }
  .nav .links a::after { content: ''; position: absolute; left: 12px; right: 12px; bottom: 4px; height: 1px; background: currentColor; transform: scaleX(0); transform-origin: left; transition: transform .3s var(--ease); }
  .nav .links a:hover { color: var(--ink); }
  .nav .links a:hover::after { transform: scaleX(1); }
  .brand img { transition: transform .5s var(--ease); }
  .brand:hover img { transform: rotate(-12deg) scale(1.08); }""")
rep(".mtabs button:hover { color: var(--ink); background: rgba(255,255,255,.05); }",
    ".mtabs button { transition: color .2s, background .25s, transform .2s var(--ease); }\n  .mtabs button:hover { color: var(--ink); background: rgba(255,255,255,.07); transform: translateY(-1px); }\n  .mtabs button:active { transform: translateY(1px); }")
rep(".seg button:hover { color: var(--ink); background: rgba(255,255,255,.05); }",
    ".seg button { transition: color .2s, background .25s, transform .2s var(--ease); }\n  .seg button:hover { color: var(--ink); background: rgba(255,255,255,.07); transform: translateY(-1px); }")
rep(".chip:hover { background: rgba(255,255,255,.1); border-color: rgba(255,255,255,.22); }",
    ".chip:hover { background: rgba(255,255,255,.1); border-color: rgba(255,255,255,.22); transform: translateY(-1px); }")
rep("footer a { color: var(--muted); transition: color .2s; }", "footer a { color: var(--muted); transition: color .2s; padding: 12px 0; margin: -12px 0; }")

# axe: the chip's name is its visible text; the result list can take focus
rep(' aria-label="Скопировать команду установки через Scoop">', ' title="Скопировать команду установки через Scoop">')
rep('<div class="rows" id="rows" role="listbox" aria-label="Команды">', '<div class="rows" id="rows" role="listbox" aria-label="Команды" tabindex="0">')

# no-GL: both windows show their first picture as a plain image
rep('<img class="fb" alt="Медиатека Moonbow в тёмной и светлой теме" src="">', '<img class="fb" alt="Медиатека Moonbow в тёмной и светлой теме" src="" data-fb="library">')
rep('<img class="fb" alt="Окно Moonbow: медиатека, фильм, сериал, музыка, колорист и торренты" src="">', '<img class="fb" alt="Окно Moonbow: медиатека, фильм, сериал, музыка, колорист и торренты" src="" data-fb="library">')

# phone: composed for 390, not squeezed
rep("  @media (prefers-reduced-motion: reduce) { .modes { height: auto; }",
    """  @media (max-width: 760px) {
    .nav { padding: 12px 16px; grid-template-columns: 1fr auto; }
    .nav .links, .gh { display: none; }
    .hero-copy { padding: 0 16px; }
    .sub { font-size: 17px; }
    .fine { flex-direction: column; gap: 8px; }
    .modes { height: 520vh; }
    .modes .stage { padding: 64px 16px 16px; gap: 14px; }
    .shot, .themes .shot { height: auto; width: calc(100vw - 32px); max-height: none; }
    .float { display: none; }
    .mtabs { flex-wrap: wrap; justify-content: center; }
    .mtabs button, .seg button { padding: 10px 12px; font-size: 14px; }
    .mdesc { font-size: 15px; max-width: 34ch; }
    .try { padding: 72px 16px 32px; gap: 22px; }
    .screen { aspect-ratio: 3 / 4; }
    .pal { left: 4%; right: 4%; width: auto; top: 5%; }
    .rows { max-height: 300px; }
    .pal .foot { display: none; }
    .bar-top .title, .bar-top .wc, .icons, .vol, .bar-bottom > svg:first-child { display: none; }
    .bar-bottom { gap: 12px; padding: 0 14px; }
    .themes { padding: 72px 16px 32px; }
    .close .inner { padding: 0 16px; }
    .close p { font-size: 17px; }
    footer { flex-direction: column; gap: 6px; padding: 20px 16px; }
  }
  @media (prefers-reduced-motion: reduce) { .modes { height: auto; }""")

# phone GPU: the sky draws at a lower resolution there
rep("const size = () => { const d = Math.min(devicePixelRatio || 1, 1.5); cv.width = cv.clientWidth * d; cv.height = cv.clientHeight * d; gl.viewport(0, 0, cv.width, cv.height); };",
    "const size = () => { const d = innerWidth < 760 ? .6 : Math.min(devicePixelRatio || 1, 1.5); cv.width = cv.clientWidth * d; cv.height = cv.clientHeight * d; gl.viewport(0, 0, cv.width, cv.height); };")
open(p, 'w', encoding='utf-8').write(s)

j = os.path.join(here, 'sections.js')
t = open(j, encoding='utf-8').read()
for a, b in [
    ("const size = () => { const d = Math.min(devicePixelRatio || 1, 1.5);", "const size = () => { const d = innerWidth < 760 ? .6 : Math.min(devicePixelRatio || 1, 1.5);"),
    ("/* the copy chips at the close copy too */", "/* no-GL and the first frame: every window shows its first picture as a plain image */\ndocument.querySelectorAll('img.fb[data-fb]').forEach(i => { if (!i.getAttribute('src')) i.src = IMAGES[i.dataset.fb]; });"),
]:
    assert a in t, a[:60]; t = t.replace(a, b, 1)
open(j, 'w', encoding='utf-8').write(t)
print('patched')
