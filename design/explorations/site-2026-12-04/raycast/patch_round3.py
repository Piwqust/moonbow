"""Round 3 after the second critic (6.8): one selected-row style, OSD lifecycle, screen two fits 900 px, hero details."""
import os
here = os.path.dirname(os.path.abspath(__file__))
p = os.path.join(here, 'index.src.html')
s = open(p, encoding='utf-8').read()

def rep(a, b):
    global s
    assert a in s, 'missing: ' + a[:70]
    s = s.replace(a, b, 1)

rep(".row.on, .row:hover { background: var(--row); color: #fff; }",
    ".row:hover { background: rgba(255,255,255,.05); color: #fff; }\n  .row.on { background: rgba(255,255,255,.1); color: #fff; box-shadow: inset 2px 0 0 #BFE6D8; }")
rep(".row.done { background: #F3F3F5; color: #0B0C10; }", ".row.done { background: rgba(191,230,216,.22); }")
rep(".vol i { position: absolute; left: 0; top: 0; bottom: 0; width: 70%; border-radius: 2px; background: #C9CAD0; transition: width .2s; }",
    ".vol i { position: absolute; left: 0; top: 0; bottom: 0; width: 70%; border-radius: 2px; background: #C9CAD0; transition: width .3s var(--ease), background .3s, box-shadow .3s; }\n  .vol.flash i { background: #fff; box-shadow: 0 0 10px rgba(191,230,216,.8); }")
# hints live in the palette's own footer, as in the app
rep(".hint { font-family: var(--mono); font-size: 12.5px; color: var(--faint); margin-top: -10px; }",
    ".pal .foot { display: flex; gap: 14px; padding: 9px 14px; border-top: 1px solid rgba(255,255,255,.07); font-size: 12px; color: var(--faint); }\n  .pal .foot kbd { font-family: var(--mono); font-size: 11px; color: #C2C3C9; border: 1px solid rgba(255,255,255,.1); border-radius: 4px; padding: 0 5px; margin-right: 4px; }")
rep('      <div class="hint">↑ ↓ выбрать · Enter выполнить · Esc очистить</div>\n', '')
rep('<div class="rows" id="rows" role="listbox" aria-label="Команды"></div>',
    '<div class="rows" id="rows" role="listbox" aria-label="Команды"></div>\n            <div class="foot" aria-hidden="true"><span><kbd>↑↓</kbd>выбрать</span><span><kbd>Enter</kbd>выполнить</span><span><kbd>Esc</kbd>очистить</span></div>')
rep(".rows { max-height: 286px;", ".rows { max-height: 250px;")
rep('<p>Нажмите <kbd>Ctrl+K</kbd> и начните печатать: субтитры, громкость, скорость. Здесь поиск работает как в плеере, и команда сразу срабатывает в окне.</p>',
    '<p>Нажмите <kbd>Ctrl+K</kbd> и начните печатать: субтитры, громкость, скорость. Команда сразу сработает в окне ниже.</p>')
# hero details
rep("музыка, торренты и субтитры в одном окне", "музыка, торренты и&nbsp;субтитры в одном окне")
rep("step(.9993,s)", "step(.99965,s)")
rep("col+=vec3(.85,.9,1.)*max(st,0.)*.7;", "col+=vec3(.85,.9,1.)*max(st,0.)*.45;")
rep("  .btn.lg:hover svg { transform: scale(1.12) rotate(-4deg); }",
    """  .btn.lg:hover svg { transform: scale(1.12) rotate(-4deg); }
  .btn.lg { position: relative; overflow: hidden; }
  .btn.lg::after { content: ''; position: absolute; top: 0; bottom: 0; left: -40%; width: 30%; pointer-events: none;
    background: linear-gradient(100deg, transparent, rgba(255,214,190,.55), rgba(205,240,226,.6), rgba(190,214,255,.55), transparent);
    transform: skewX(-18deg) translateX(0); opacity: 0; }
  .btn.lg:hover::after { animation: sheen .9s var(--ease); }
  @keyframes sheen { 0% { opacity: 0; transform: skewX(-18deg) translateX(0); } 20% { opacity: 1; } 100% { opacity: 0; transform: skewX(-18deg) translateX(520%); } }""")
open(p, 'w', encoding='utf-8').write(s)

j = os.path.join(here, 'palette.js')
t = open(j, encoding='utf-8').read()
for a, b in [
    ("osdT = setTimeout(() => osd.classList.remove('on'), 1600); };",
     "osdT = setTimeout(() => osd.classList.remove('on'), 1200); };\n  const flashVol = () => { const b = vol.parentElement; b.classList.add('flash'); setTimeout(() => b.classList.remove('flash'), 600); };"),
    ("v = Math.min(100, v + 5); vol.style.width = v + '%';", "v = Math.min(100, v + 5); vol.style.width = v + '%'; flashVol();"),
    ("v = Math.max(0, v - 5); vol.style.width = v + '%';", "v = Math.max(0, v - 5); vol.style.width = v + '%'; flashVol();"),
    ("q.addEventListener('input', () => { sel = 0; render(); });", "q.addEventListener('input', () => { sel = 0; osd.classList.remove('on'); render(); });"),
]:
    assert a in t, a[:60]; t = t.replace(a, b, 1)
open(j, 'w', encoding='utf-8').write(t)
print('patched')
