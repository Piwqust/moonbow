"""Round 8, from the critic (7.2): soft hero bottom, feathered horizon and finer glitter at the close, the active mode
label lit with the spectrum and the window's scale varying per mode, no blurred ring behind the number, the colorist
shots re-taken from a "Фильмы" folder."""
import os
from PIL import Image
here = os.path.dirname(os.path.abspath(__file__))
raw = os.path.join(here, 'shots-raw')
Image.open(os.path.join(raw, 'falsecolor.png')).convert('RGB').resize((1600, 1027), Image.LANCZOS).save(os.path.join(here, 'modes', 'colorist.jpg'), quality=82)
for k in ('scopes', 'grade'):
    im = Image.open(os.path.join(raw, k + '.png')).convert('RGB'); im.resize((900, round(im.height * 900 / im.width)), Image.LANCZOS).save(os.path.join(here, 'modes', k + '.jpg'), quality=82)
im = Image.open(os.path.join(raw, 'falsecolor.png')).convert('RGB'); w, h = im.size; cw = int(h * 4 / 5); x0 = min(700, w - cw)
im.crop((x0, 0, x0 + cw, h)).resize((880, 1100), Image.LANCZOS).save(os.path.join(here, 'modes-m', 'colorist.jpg'), quality=78)

p = os.path.join(here, 'index.src.html')
s = open(p, encoding='utf-8').read()
def rep(a, b):
    global s
    assert a in s, 'missing: ' + a[:90]
    s = s.replace(a, b, 1)

# hero bottom: the light and the window fade out instead of ending on a ruler line
rep("  #sky { position: absolute; inset: 0; width: 100%; height: 100%; z-index: -1; display: block; }",
    "  #sky { position: absolute; inset: 0; width: 100%; height: 100%; z-index: -1; display: block; -webkit-mask: linear-gradient(#000 72%, transparent); mask: linear-gradient(#000 72%, transparent); }")
rep("-webkit-mask: linear-gradient(#000 55%, transparent 92%); mask: linear-gradient(#000 55%, transparent 92%);",
    "-webkit-mask: linear-gradient(#000 18%, transparent 41%); mask: linear-gradient(#000 18%, transparent 41%);")
# modes: the active label carries the spectrum; the window breathes per mode
rep("  .mtabs button[aria-selected=\"true\"] { color: var(--ink); }",
    """  .mtabs button[aria-selected="true"] { color: transparent; background: linear-gradient(100deg, #F3F3F5 30%, #CDF0E2 60%, #FFE3A8 85%, #FFD6BE); -webkit-background-clip: text; background-clip: text; }
  .mtabs button:hover:not([aria-selected="true"]) { color: #B9BAC1; transform: translateX(8px); }""")
rep("  .shot { position: relative; justify-self: end; width: min(100%, calc((100vh - 170px) * 1.558)); aspect-ratio: 1600 / 1027; }",
    """  .shot { position: relative; justify-self: end; width: min(100%, calc((100vh - 170px) * 1.558)); aspect-ratio: 1600 / 1027; transition: transform 1s var(--ease); }
  .stage[data-mode="series"] .shot { transform: scale(.96) translateX(-2%); }
  .stage[data-mode="music"] .shot { transform: scale(.9) translateY(2%); }
  .stage[data-mode="subtitles"] .shot { transform: scale(1.02); }
  .stage[data-mode="colorist"] .shot { transform: scale(.86) translateX(-4%); }
  .stage[data-mode="library"] .shot { transform: scale(.95); }""")
# VS: no blurred ring, no dead band
rep("""  .vs::before { content: ''; position: absolute; z-index: -1; left: -10%; top: 6%; width: 70%; aspect-ratio: 1; border-radius: 50%; pointer-events: none;
    background: radial-gradient(circle, transparent 58%, rgba(190,214,255,.07) 61%, rgba(205,240,226,.08) 63%, rgba(255,227,168,.06) 65%, rgba(255,214,190,.05) 67%, transparent 70%); filter: blur(6px); }
""", "")
rep(".vs { position: relative; isolation: isolate; padding: 120px 48px 90px;", ".vs { position: relative; isolation: isolate; padding: 110px 48px 60px;")
# phone spacing
rep("    .hero { padding-top: 96px; }", "    .hero { padding-top: 96px; min-height: 0; height: 92vh; }\n    .vs { padding-top: 96px; }")
rep("@media (max-width: 760px) {\n    .nav { padding: 12px 16px; grid-template-columns: 1fr auto; }",
    "@media (max-width: 760px) {\n    .stage[data-mode] .shot { transform: none; }\n    .nav { padding: 12px 16px; grid-template-columns: 1fr auto; }")
open(p, 'w', encoding='utf-8').write(s)

# close: the bow fades into the horizon, a soft band hides the seam, glitter is finer and softer
j = os.path.join(here, 'sections.js')
t = open(j, encoding='utf-8').read()
for a, b in [
    ("float bow=exp(-d*d*2.2)*smoothstep(.1,.6,sin(ang))*", "float bow=exp(-d*d*2.2)*smoothstep(.1,.6,sin(ang))*smoothstep(hz,hz+.07,uv.y)*"),
    ("float sp=n(q*vec2(26.,120.)+vec2(T*.4,-T*1.6)); float glit=smoothstep(.8,.97,sp*.62+rip*.5)*path*smoothstep(1.,.55,depth);",
     "float sp=n(q*vec2(46.,210.)+vec2(T*.4,-T*1.6)); float glit=smoothstep(.82,.98,sp*.62+rip*.5)*path*smoothstep(1.,.5,depth)*smoothstep(0.,.05,hz-uv.y);"),
    ("col+=vec3(.82,.88,1.)*glit*.95+vec3(.6,.7,.9)*path*.035;", "col+=vec3(.82,.88,1.)*glit*.8+vec3(.6,.7,.9)*path*.035;"),
    ("      float l=dot(col-vec3(.027,.031,.043),vec3(.333));", "      col+=vec3(.55,.65,.85)*exp(-pow((uv.y-hz)/.022,2.))*.07;\n      float l=dot(col-vec3(.027,.031,.043),vec3(.333));"),
]:
    assert a in t, a[:60]; t = t.replace(a, b, 1)
open(j, 'w', encoding='utf-8').write(t)
print('patched')
