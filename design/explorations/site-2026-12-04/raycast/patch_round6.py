"""Round 6, from the critic (7.15): sharp phone crops, true bar widths under reduced motion, collisions, the looks wipe
rises as a moonbow from under the window, the hero bow answers the product (drops onto the window as you scroll, its
spectrum spills along the window's top edge), tighter rhythm, font swap with preload, full-resolution phone shaders."""
import os
here = os.path.dirname(os.path.abspath(__file__))
p = os.path.join(here, 'index.src.html')
s = open(p, encoding='utf-8').read()

def rep(a, b, where='page'):
    global s
    assert a in s, 'missing: ' + a[:90]
    s = s.replace(a, b, 1)

rep("font-weight: 100 900; font-display: optional; }", "font-weight: 100 900; font-display: swap; }")
rep(".float.l { left: -9%; bottom: -7%;", ".float.l { left: 3%; bottom: -10%;")
rep(".close .inner { position: relative; display: grid; justify-items: center; gap: 20px; margin-top: -14vh; }",
    ".close .inner { position: relative; display: grid; justify-items: center; gap: 20px; margin-top: -6vh; }")
rep(".close { position: relative; height: 100vh; min-height: 680px;", ".close { position: relative; height: 100vh; min-height: 680px; padding-top: 80px; box-sizing: border-box;")
rep(".vs { min-height: 100vh; padding: 110px 48px 64px;", ".vs { padding: 150px 48px 110px;")
rep("  @media (prefers-reduced-motion: reduce) { .peek { animation: none; }",
    "  @media (prefers-reduced-motion: reduce) { .race .bar i { transform: none; transition: none; } }\n  @media (prefers-reduced-motion: reduce) { .peek { animation: none; }")
# phone: the crops are their own sharp pictures now, shown whole
rep("    .shot canvas, .shot img.fb { inset: auto; width: 255%; height: auto; aspect-ratio: 1600 / 1027; left: var(--crop, -48%); top: 0; transition: left .6s var(--ease); border-radius: 0; box-shadow: none; object-fit: cover; }",
    "    .shot canvas, .shot img.fb { inset: 0; width: 100%; height: 100%; aspect-ratio: auto; border-radius: 0; box-shadow: none; object-fit: cover; }")
for dead in ['    .stage[data-mode="library"] .shot, .stage[data-mode="series"] .shot { --crop: -40%; }\n',
             '    .stage[data-mode="film"] .shot, .stage[data-mode="colorist"] .shot { --crop: -78%; }\n',
             '    .stage[data-mode="music"] .shot { --crop: -20%; }\n',
             '    .stage[data-mode="subtitles"] .shot { --crop: -150%; }\n',
             '    .themes .shot { --crop: -40%; }\n']:
    s = s.replace(dead, '', 1)

# hero shader: the bow lowers onto the window with scroll, and its spectrum spills along the window's top edge
rep("uniform vec2 R; uniform float T; uniform float A;", "uniform vec2 R; uniform float T; uniform float A; uniform float S; uniform vec2 W;")
rep("float k=clamp(asp,.42,1.); float r=(.38+.68*k)+.004*sin(T*.3); vec2 c=vec2(0.,.56-r);",
    "float k=clamp(asp,.42,1.); float r=(.38+.68*k)+.004*sin(T*.3)-S*.2; vec2 c=vec2(0.,.56-r-S*.12-.2*S);")
rep("    vec3 col=spec(x1)*I1+spec(1.-x2)*I2;                       /* the second bow has its colours reversed */",
    """    I1*=1.+S*.9;
    vec3 col=spec(x1)*I1+spec(1.-x2)*I2;                       /* the second bow has its colours reversed */
    float inX=smoothstep(W.y+.03,W.y-.05,abs(p.x));           /* light from the bow lands on the window's top edge */
    col+=spec(.5+.45*sin(p.x*2.6+T*.25))*exp(-pow((uv.y-W.x)/.012,2.))*inX*(.22+.55*S);
    col+=vec3(.62,.76,1.)*exp(-pow((uv.y-W.x-.05)/.11,2.))*inX*(.04+.08*S);""")
rep("const uR = gl.getUniformLocation(pr, 'R'), uT = gl.getUniformLocation(pr, 'T'), uA = gl.getUniformLocation(pr, 'A');",
    "const uR = gl.getUniformLocation(pr, 'R'), uT = gl.getUniformLocation(pr, 'T'), uA = gl.getUniformLocation(pr, 'A'), uS = gl.getUniformLocation(pr, 'S'), uW = gl.getUniformLocation(pr, 'W');\n  const peek = document.querySelector('.peek');")
rep("gl.uniform2f(uR, cv.width, cv.height); gl.uniform1f(uT, reduce ? 8 : t + 8); gl.uniform1f(uA, a * a * (3 - 2 * a));",
    """gl.uniform2f(uR, cv.width, cv.height); gl.uniform1f(uT, reduce ? 8 : t + 8); gl.uniform1f(uA, a * a * (3 - 2 * a));
    const cr = cv.getBoundingClientRect(), pk = peek.getBoundingClientRect();
    gl.uniform1f(uS, reduce ? 0 : Math.min(1, Math.max(0, -cr.top / cr.height)));
    gl.uniform2f(uW, 1 - (pk.top - cr.top) / cr.height, pk.width / 2 / cr.height);""")
rep("const size = () => { const d = innerWidth < 760 ? .6 : Math.min(devicePixelRatio || 1, 1.5);", "const size = () => { const d = innerWidth < 760 ? 1 : Math.min(devicePixelRatio || 1, 1.5);")
open(p, 'w', encoding='utf-8').write(s)

# sections.js: phone takes the sharp crops; the looks wipe rises like a bow; less doubling at the seam
j = os.path.join(here, 'sections.js')
t = open(j, encoding='utf-8').read()
for a, b in [
    ("const size = () => { const d = innerWidth < 760 ? .6 : Math.min(devicePixelRatio || 1, 1.5);", "const size = () => { const d = innerWidth < 760 ? 1 : Math.min(devicePixelRatio || 1, 1.5);"),
    ("vec2 off=vec2(glow*.012,0.);", "vec2 off=vec2(glow*.004,0.);"),
    ("const m = Morph(cv, keys.map(k => IMAGES[k]), 0);", "const m = Morph(cv, keys.map(k => IMG(k)), 0);"),
    ("if (!m.ready) fb.src = IMAGES[keys[i]];", "if (!m.ready) fb.src = IMG(keys[i]);"),
    ("const m = Morph(cv, keys.map(k => IMAGES[k]), 1);", "const m = Morph(cv, keys.map(k => IMG(k)), 1);"),
    ("if (!m.ready || reduce) { cur = to; m.from = m.to = to; m.t = 0; fb.src = IMAGES[keys[to]]; return; }", "if (!m.ready || reduce) { cur = to; m.from = m.to = to; m.t = 0; fb.src = IMG(keys[to]); return; }"),
    ("m.from = cur; m.to = to; m.c = c || [.5, .5]; anim = { start: performance.now() }; cur = to;", "m.from = cur; m.to = to; m.c = [.5, -.55]; anim = { start: performance.now() }; cur = to;"),
    ("document.querySelectorAll('img[data-fb]').forEach(i => { if (!i.getAttribute('src')) i.src = IMAGES[i.dataset.fb]; });",
     "document.querySelectorAll('img[data-fb]').forEach(i => { if (!i.getAttribute('src')) i.src = i.classList.contains('peek') ? IMAGES[i.dataset.fb] : IMG(i.dataset.fb); });"),
    ("/* ---------- shared GL helpers", "/* a phone gets sharp 4:5 crops made for it; everything else the whole window */\nconst IMG = k => (innerWidth < 760 && IMAGES[k + '_m']) || IMAGES[k];\n\n/* ---------- shared GL helpers"),
]:
    assert a in t, a[:70]; t = t.replace(a, b, 1)
open(j, 'w', encoding='utf-8').write(t)

b = os.path.join(here, 'build.py')
u = open(b, encoding='utf-8').read()
a = "out = src\n"
assert a in u
u = u.replace(a, """for f in sorted(os.listdir(os.path.join(here, 'modes-m'))):
    if f.endswith('.jpg'):
        images[f[:-4] + '_m'] = 'data:image/jpeg;base64,' + base64.b64encode(open(os.path.join(here, 'modes-m', f), 'rb').read()).decode()
out = src
""", 1)
open(b, 'w', encoding='utf-8').write(u)
print('patched')
