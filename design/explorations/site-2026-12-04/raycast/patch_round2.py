"""Round 2 of index.src.html after the outside critic (6.25): search, hero rhythm, one CTA, contrast, OSD, seek bar."""
import os, re
here = os.path.dirname(os.path.abspath(__file__))
p = os.path.join(here, 'index.src.html')
s = open(p, encoding='utf-8').read()

def rep(a, b, count=1):
    global s
    assert a in s, 'missing: ' + a[:70]
    s = s.replace(a, b, count)

# contrast: small grey text reaches 4.5:1 on the ground
rep("--faint: #63646C;", "--faint: #8E8F99;")

# nav: a plain bar over the art, no floating pill; download as a ghost button so the hero keeps the one white CTA
rep("""  .nav { position: fixed; top: 16px; left: 50%; transform: translateX(-50%); width: min(1200px, calc(100% - 48px)); z-index: 20;
    display: flex; align-items: center; gap: 8px; padding: 10px 10px 10px 18px; border: 1px solid var(--line); border-radius: 16px;
    background: rgba(12,13,17,.72); backdrop-filter: blur(14px); -webkit-backdrop-filter: blur(14px); }""",
"""  .nav { position: fixed; top: 0; left: 0; right: 0; z-index: 20; display: grid; grid-template-columns: 1fr auto 1fr; align-items: center;
    padding: 16px 32px; background: linear-gradient(rgba(7,8,11,.9), rgba(7,8,11,0)); }
  .nav .end { display: flex; justify-content: flex-end; align-items: center; gap: 6px; }""")
rep(".brand { display: flex; align-items: center; gap: 10px; font-weight: 620; font-size: 16px; margin-right: auto; }",
    ".brand { display: flex; align-items: center; gap: 10px; font-weight: 620; font-size: 16px; justify-self: start; }")
rep(".nav .links { display: flex; gap: 4px; margin-right: auto; }", ".nav .links { display: flex; gap: 4px; }")
rep("""  .btn.lg { font-size: 16px; padding: 13px 20px; }""",
"""  .btn.lg { font-size: 16px; padding: 14px 22px; transition: transform .25s var(--ease), box-shadow .35s var(--ease), background .2s; }
  .btn.lg svg { transition: transform .35s var(--ease); }
  .btn.lg:hover { transform: translateY(-2px); box-shadow: 0 1px 0 rgba(255,255,255,.6) inset, 0 12px 32px rgba(0,0,0,.45),
    0 0 0 1px rgba(255,255,255,.5), 0 0 34px rgba(170,235,215,.38), 0 0 70px rgba(255,205,165,.2); }
  .btn.lg:hover svg { transform: scale(1.12) rotate(-4deg); }
  .btn.ghost { background: transparent; color: var(--ink); box-shadow: inset 0 0 0 1px rgba(255,255,255,.24); }
  .btn.ghost:hover { background: rgba(255,255,255,.08); box-shadow: inset 0 0 0 1px rgba(255,255,255,.4); }""")

# hero: one centred block, the button right under the line, a soft dark pool behind the words
rep(".hero { position: relative; height: 100vh; min-height: 720px; overflow: hidden; isolation: isolate; display: grid; grid-template-rows: 1fr auto; justify-items: center; text-align: center; }",
    ".hero { position: relative; height: 100vh; min-height: 720px; overflow: hidden; isolation: isolate; display: grid; place-items: center; text-align: center; }")
rep(".hero-copy { align-self: center; margin-top: 4vh; display: grid; justify-items: center; gap: 22px; padding: 0 24px; }",
    """.hero-copy { position: relative; margin-top: 2vh; display: grid; justify-items: center; gap: 22px; padding: 0 24px; }
  .hero-copy::before { content: ''; position: absolute; inset: -70px -160px; z-index: -1; pointer-events: none;
    background: radial-gradient(closest-side, rgba(7,8,11,.82), rgba(7,8,11,.55) 55%, rgba(7,8,11,0)); }""")
rep(".get { padding-bottom: 7vh; display: grid; justify-items: center; gap: 14px; }", ".get { margin-top: 14px; display: grid; justify-items: center; gap: 14px; }")
rep(""".fine { font-family: var(--mono); font-size: 12.5px; color: var(--faint); line-height: 1.7; }
  .fine b { color: var(--muted); font-weight: 400; }""",
""".fine { font-size: 13.5px; color: var(--faint); display: flex; align-items: center; gap: 12px; }
  .chip { font-family: var(--mono); font-size: 12.5px; color: #C9CAD1; background: rgba(255,255,255,.05); border: 1px solid rgba(255,255,255,.1);
    border-radius: 7px; padding: 5px 9px; display: inline-flex; align-items: center; gap: 8px; cursor: pointer; transition: background .2s, border-color .2s, transform .15s; }
  .chip:hover { background: rgba(255,255,255,.1); border-color: rgba(255,255,255,.22); }
  .chip:active { transform: scale(.97); }
  .chip svg { width: 13px; height: 13px; }""")

# palette off the actor's face; OSD and a subtitle line so commands visibly do something
rep(".pal { position: absolute; z-index: 2; left: 50%; top: 8%; transform: translateX(-50%); width: min(560px, 86%);",
    ".pal { position: absolute; z-index: 4; right: 5%; top: 8%; width: min(500px, 54%);")
rep(".rows { max-height: 300px;", ".rows { max-height: 286px;")
rep(".row.done { background: #F3F3F5; color: #0B0C10; }",
""".row.done { background: #F3F3F5; color: #0B0C10; }
  .osd { position: absolute; z-index: 3; left: 24px; top: 20px; font-size: 22px; font-weight: 600; letter-spacing: -0.01em; color: #fff;
    text-shadow: 0 2px 10px rgba(0,0,0,.75); opacity: 0; transform: translateY(-4px); transition: opacity .2s, transform .25s var(--ease); pointer-events: none; }
  .osd.on { opacity: 1; transform: none; }
  .subline { position: absolute; z-index: 2; left: 0; right: 0; bottom: 8%; text-align: center; font: 600 24px 'Segoe UI', 'Onest', sans-serif; color: #fff;
    text-shadow: 0 0 2px #000, 0 0 2px #000, 0 2px 6px rgba(0,0,0,.8); transition: font-size .2s; pointer-events: none; }
  .subline[hidden] { display: none; }""")
rep(".empty { padding: 18px 12px; color: var(--faint); font-size: 14px; }", ".empty { padding: 12px 10px 4px; color: var(--muted); font-size: 13.5px; }")

# seek and volume drawn like a finished product
rep(""".seek { flex: 1; height: 26px; border-radius: 6px; background: #0C0D10; position: relative; overflow: hidden; }
  .seek i { position: absolute; left: 0; top: 0; bottom: 0; width: 31%; background: #55565C; }
  .seek i::after { content: ''; position: absolute; right: -1px; top: 0; bottom: 0; width: 3px; background: #fff; border-radius: 2px; }
  .seek b { position: absolute; top: 6px; bottom: 6px; width: 1px; background: rgba(255,255,255,.18); }
  .vol { width: 80px; height: 14px; background: linear-gradient(to top left, #3A3B41 50%, transparent 50%); opacity: .9; }""",
""".seek { flex: 1; height: 5px; border-radius: 3px; background: rgba(255,255,255,.13); position: relative; }
  .seek u { position: absolute; left: 0; top: 0; bottom: 0; width: 47%; border-radius: 3px; background: rgba(255,255,255,.22); }
  .seek i { position: absolute; left: 0; top: 0; bottom: 0; width: 31%; border-radius: 3px; background: #EDEDF0; }
  .seek i::after { content: ''; position: absolute; right: -6px; top: 50%; width: 12px; height: 12px; margin-top: -6px; border-radius: 50%; background: #fff; box-shadow: 0 1px 4px rgba(0,0,0,.5); }
  .seek b { position: absolute; top: -1px; bottom: -1px; width: 3px; background: var(--chrome); }
  .vol { width: 70px; height: 4px; border-radius: 2px; background: rgba(255,255,255,.16); position: relative; }
  .vol i { position: absolute; left: 0; top: 0; bottom: 0; width: 70%; border-radius: 2px; background: #C9CAD0; transition: width .2s; }""")
rep(".hint { font-family: var(--mono); font-size: 12.5px; color: var(--faint); }", ".hint { font-family: var(--mono); font-size: 12.5px; color: var(--faint); margin-top: -10px; }")

# markup
WIN = '<svg viewBox="0 0 16 16" aria-hidden="true"><path fill="currentColor" d="M0 2.2 6.5 1.3v6.2H0zm7.3-1L16 0v7.5H7.3zM0 8.3h6.5v6.3L0 13.7zm7.3 0H16V16l-8.7-1.2z"/></svg>'
rep(f'''    <a class="gh" href="https://github.com/Piwqust/moonbow">GitHub</a>
    <a class="btn" href="https://github.com/Piwqust/moonbow/releases/latest">{WIN}Скачать</a>''',
f'''    <div class="end"><a class="gh" href="https://github.com/Piwqust/moonbow">GitHub</a>
    <a class="btn ghost" href="https://github.com/Piwqust/moonbow/releases/latest">Скачать</a></div>''')
rep('''        <p class="sub" data-enter="2">Фильмы, сериалы, музыка, торренты и субтитры в одном окне. Первый кадр фильма через 0,4 секунды после двойного щелчка.</p>
      </div>
      <div class="get" data-enter="3">''',
'''        <p class="sub" data-enter="2">Фильмы, сериалы, музыка, торренты и субтитры в одном окне. Первый кадр фильма через 0,4 секунды после двойного щелчка.</p>
      <div class="get" data-enter="3">''')
rep('''        <div class="fine"><b>Windows 10 и 11, x64</b> · бесплатно, GPL-3.0<br>scoop install moonbow</div>
      </div>
    </section>''',
'''        <div class="fine"><span>Windows 10 и 11 · бесплатно, GPL-3.0</span>
          <button class="chip" type="button" data-copy="scoop install moonbow" aria-label="Скопировать команду установки через Scoop">scoop install moonbow<svg class="ico" viewBox="0 0 24 24" aria-hidden="true"><rect x="8" y="8" width="12" height="12" rx="2"/><path d="M16 8V6a2 2 0 0 0-2-2H6a2 2 0 0 0-2 2v8a2 2 0 0 0 2 2h2"/></svg></button></div>
      </div>
      </div>
    </section>''')
rep('''        <div class="screen">
          <div class="pal">''',
'''        <div class="screen">
          <div class="osd" id="osd" aria-live="polite"></div>
          <div class="subline" id="subline">Ещё один рейс, и я сойду на берег.</div>
          <div class="pal">''')
rep('<span class="seek"><i></i><b style="left:22%"></b><b style="left:48%"></b><b style="left:71%"></b></span>',
    '<span class="seek"><u></u><i></i><b style="left:22%"></b><b style="left:58%"></b><b style="left:79%"></b></span>')
rep('<span class="vol"></span>', '<svg class="ico" viewBox="0 0 24 24"><path d="M4 9.5h3l4.5-4v13L7 14.5H4z"/><path d="M15 9a4 4 0 0 1 0 6M17.5 6.5a7.5 7.5 0 0 1 0 11"/></svg><span class="vol"><i id="vol"></i></span>')
rep('<span class="play"><svg class="ico" viewBox="0 0 24 24" style="fill:currentColor"><path d="M8 5.5v13l10-6.5z"/></svg></span>',
    '<span class="play" id="play"><svg class="ico" viewBox="0 0 24 24" style="fill:currentColor"><path d="M7.5 5.5h3v13h-3zM13.5 5.5h3v13h-3z"/></svg></span>')
rep('<p>Нажмите <kbd>Ctrl+K</kbd> и начните печатать: субтитры, громкость, скорость. Поиск ниже работает так же, как в плеере.</p>',
    '<p>Нажмите <kbd>Ctrl+K</kbd> и начните печатать: субтитры, громкость, скорость. Здесь поиск работает как в плеере, и команда сразу срабатывает в окне.</p>')

# search + reactions: replace the palette script
start = s.index('/* ---------- the palette')
end = s.index('</script>', start)
s = s[:start] + open(os.path.join(here, 'palette.js'), encoding='utf-8').read() + '\n' + s[end:]
open(p, 'w', encoding='utf-8').write(s)
print('patched')
