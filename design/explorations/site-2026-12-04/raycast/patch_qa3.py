"""awwwards QA pass 3, from the second critic (6.75): no half-wiped stops, phone crops per mode, tab strip snaps,
short palette prompt on phone, a fuller footer. Not taken: left-aligned layouts (owner wants everything centred) and a
window peeking into the hero (one screen, one section)."""
import os
here = os.path.dirname(os.path.abspath(__file__))
p = os.path.join(here, 'index.src.html')
s = open(p, encoding='utf-8').read()

def rep(a, b):
    global s
    assert a in s, 'missing: ' + a[:80]
    s = s.replace(a, b, 1)

# phone: each mode crops to the part that matters; the tab strip snaps and fades at its edge
rep("    .shot canvas, .shot img.fb { inset: auto; width: 255%; height: auto; aspect-ratio: 1600 / 1027; left: -48%; top: 0;",
    "    .shot canvas, .shot img.fb { inset: auto; width: 255%; height: auto; aspect-ratio: 1600 / 1027; left: var(--crop, -48%); top: 0; transition: left .6s var(--ease);")
rep("    .mtabs button { flex: none; }",
    """    .mtabs button { flex: none; scroll-snap-align: center; }
    .mtabs { scroll-snap-type: x mandatory; -webkit-mask: linear-gradient(90deg, #000 85%, transparent); mask: linear-gradient(90deg, #000 85%, transparent); }
    .stage[data-mode="library"] .shot, .stage[data-mode="series"] .shot { --crop: -40%; }
    .stage[data-mode="film"] .shot, .stage[data-mode="colorist"] .shot { --crop: -78%; }
    .stage[data-mode="music"] .shot { --crop: -20%; }
    .stage[data-mode="subtitles"] .shot { --crop: -150%; }
    .themes .shot { --crop: -40%; }""")

# footer with the links people look for
rep('  <footer><span>Moonbow · GPL-3.0</span><a href="https://github.com/Piwqust/moonbow">Исходный код на GitHub</a></footer>',
    '''  <footer><span>Moonbow · бесплатно, GPL-3.0 · Windows 10 и 11</span>
    <nav class="flinks" aria-label="Ссылки"><a href="https://github.com/Piwqust/moonbow/releases">Все версии</a><a href="https://github.com/Piwqust/moonbow/issues">Сообщить об ошибке</a><a href="https://github.com/Piwqust/moonbow">Исходный код на GitHub</a></nav></footer>''')
rep("footer a { color: var(--muted);", ".flinks { display: flex; gap: 22px; flex-wrap: wrap; }\n  footer a { color: var(--muted);")
open(p, 'w', encoding='utf-8').write(s)

j = os.path.join(here, 'sections.js')
t = open(j, encoding='utf-8').read()
# a stop mid-wipe is rare: each mode holds 75 % of its stretch and the wipe takes the last 25 %
rep_js = [("const t = Math.min(1, Math.max(0, (f - .45) / .45));", "const t = Math.min(1, Math.max(0, (f - .72) / .25));")]
for a, b in rep_js:
    assert a in t, a; t = t.replace(a, b, 1)
open(j, 'w', encoding='utf-8').write(t)

pj = os.path.join(here, 'palette.js')
u = open(pj, encoding='utf-8').read()
a = "  render();\n\n  // until the visitor types"
assert a in u
u = u.replace(a, "  if (innerWidth < 760) q.placeholder = 'Найти команду';\n  render();\n\n  // until the visitor types", 1)
open(pj, 'w', encoding='utf-8').write(u)

# palette.js lives spliced inside the page source: splice the new copy
s = open(p, encoding='utf-8').read()
a0 = s.index('/* ---------- the palette'); b0 = s.index('/*SECTIONS_JS*/', a0)
s = s[:a0] + u + '\n' + s[b0:]
open(p, 'w', encoding='utf-8').write(s)
print('patched')
