"""Round 7, from the critic (7.1): the hero shows the music view (no repeat of the Film state), fewer repeats of one
still, sharper phone crops, less dead space, a faint bow behind the speed number, a label on the false-colour frame,
and a deployable dist/ build with images as separate WebP files."""
import os
from PIL import Image
here = os.path.dirname(os.path.abspath(__file__))
raw = os.path.join(here, 'shots-raw')
arch = os.path.normpath(os.path.join(here, '..', '..', '..', '..', 'archive', 'web-2026-12-01', 'site', 'src', 'assets', 'shots'))

# pictures: new series grid, sharper and better-framed phone crops, the palette on the lighthouse scene
Image.open(os.path.join(raw, 'series.png')).convert('RGB').resize((1600, 1027), Image.LANCZOS).save(os.path.join(here, 'modes', 'series.jpg'), quality=82)
for src, out, x0 in [('hero.png', 'film', 620), ('series.png', 'series', 400), ('music-lyrics.png', 'music', 380), ('subtitles.png', 'subtitles', 1230),
                     (os.path.join(arch, 'falsecolor.png'), 'colorist', 700), ('home-dark.png', 'library', 40), ('home-light.png', 'light', 40),
                     ('home-oled.png', 'oled', 40), ('home-contrast.png', 'contrast', 40), ('home-sepia.png', 'sepia', 40)]:
    im = Image.open(src if os.path.isabs(src) else os.path.join(raw, src)).convert('RGB'); w, h = im.size; cw = int(h * 4 / 5); x0 = min(x0, w - cw)
    im.crop((x0, 0, x0 + cw, h)).resize((880, 1100), Image.LANCZOS).save(os.path.join(here, 'modes-m', out + '.jpg'), quality=78)
Image.open(os.path.join(os.environ['TEMP'], 'moonbow-site', 'photos-orvey', '870.jpg')).convert('RGB').save(os.path.join(here, 'frame.jpg'), quality=86)

p = os.path.join(here, 'index.src.html')
s = open(p, encoding='utf-8').read()
def rep(a, b):
    global s
    assert a in s, 'missing: ' + a[:90]
    s = s.replace(a, b, 1)

rep('<img class="peek" alt="" src="" data-fb="film" width="1600" height="1027">', '<img class="peek" alt="" src="" data-fb="music" width="1600" height="1027">')
rep('<div class="subline" id="subline">Шторм обещали к ночи.</div>', '<div class="subline" id="subline">Свет на маяке зажигают в шесть.</div>')
rep(".modes .stage { position: sticky; top: 0; height: 100vh; display: grid; grid-template-columns: minmax(300px, 30%) 1fr; align-items: center; gap: 48px; padding: 96px 48px 40px; }",
    ".modes .stage { position: sticky; top: 0; height: 100vh; display: grid; grid-template-columns: minmax(300px, 30%) 1fr; align-items: center; gap: 48px; padding: 84px 48px 28px; }")
rep(".vs { padding: 150px 48px 110px;", ".vs { position: relative; isolation: isolate; padding: 120px 48px 90px;")
rep(".themes { min-height: 100vh; padding: 100px 48px 48px;", ".themes { min-height: 92vh; padding: 80px 48px 40px;")
rep("  .vs h2 { font-size: clamp(26px, 2.2vw, 34px); max-width: 18ch; }",
    """  .vs::before { content: ''; position: absolute; z-index: -1; left: -10%; top: 6%; width: 70%; aspect-ratio: 1; border-radius: 50%; pointer-events: none;
    background: radial-gradient(circle, transparent 58%, rgba(190,214,255,.07) 61%, rgba(205,240,226,.08) 63%, rgba(255,227,168,.06) 65%, rgba(255,214,190,.05) 67%, transparent 70%); filter: blur(6px); }
  .vs h2 { font-size: clamp(26px, 2.2vw, 34px); max-width: 18ch; }""")
rep("  .stage[data-mode=\"colorist\"] .float { opacity: 1; transform: none; }",
    """  .stage[data-mode="colorist"] .float { opacity: 1; transform: none; }
  .mtag { position: absolute; z-index: 3; left: 50%; top: 9%; transform: translate(-50%, -6px); padding: 7px 12px; border-radius: 999px; font-size: 13.5px; color: #0B0C10;
    background: linear-gradient(90deg, #BED6FF, #CDF0E2, #FFE3A8); opacity: 0; transition: opacity .4s var(--ease), transform .4s var(--ease); pointer-events: none; white-space: nowrap; }
  .stage[data-mode="colorist"] .mtag { opacity: 1; transform: translate(-50%, 0); }""")
rep('          <canvas aria-hidden="true"></canvas>\n          <img class="float l"',
    '          <canvas aria-hidden="true"></canvas>\n          <span class="mtag" aria-hidden="true">Ложный цвет: экспозиция по зонам, как на кинокамере</span>\n          <img class="float l"')
open(p, 'w', encoding='utf-8').write(s)

# build.py learns --dist: the same page with pictures as WebP files beside it, for a real server
b = os.path.join(here, 'build.py')
u = open(b, encoding='utf-8').read()
if '--dist' not in u:
    u += '''
# --dist: a deployable folder. Pictures leave the HTML as WebP files (WebGL reads them fine over http).
import sys, shutil
if '--dist' in sys.argv:
    from PIL import Image
    dist = os.path.join(here, 'dist'); img = os.path.join(dist, 'img')
    os.makedirs(img, exist_ok=True)
    urls = {}
    for folder, suffix in (('modes', ''), ('modes-m', '_m')):
        for f in sorted(os.listdir(os.path.join(here, folder))):
            if f.endswith('.jpg'):
                k = f[:-4] + suffix
                Image.open(os.path.join(here, folder, f)).save(os.path.join(img, k + '.webp'), quality=80, method=6)
                urls[k] = 'img/' + k + '.webp'
    d = src
    for ph, val in [('/*ACTIONS*/[]', json.dumps(actions, ensure_ascii=False)), ('/*IMAGES*/{}', json.dumps(urls)),
                    ('/*SECTIONS_JS*/', open(os.path.join(here, 'sections.js'), encoding='utf-8').read())]:
        d = d.replace(ph, val)
    for k in ('scopes', 'grade'):
        d = d.replace(f'src="modes/{k}.jpg" data-inline="{k}"', f'src="img/{k}.webp"')
    Image.open(os.path.join(here, 'frame.jpg')).save(os.path.join(img, 'frame.webp'), quality=80, method=6)
    d = d.replace("url('frame.jpg')", "url('img/frame.webp')")
    open(os.path.join(dist, 'index.html'), 'w', encoding='utf-8').write(d)
    for f in ('logo.png', 'og.png', 'Onest-Variable.woff2', '404.html', 'robots.txt', 'sitemap.xml'):
        shutil.copy(os.path.join(here, f), dist)
    total = sum(os.path.getsize(os.path.join(r, f)) for r, _, fs in os.walk(dist) for f in fs)
    print('dist/', round(os.path.getsize(os.path.join(dist, 'index.html')) / 1e3), 'KB html,', round(total / 1e6, 2), 'MB in all')
'''
    open(b, 'w', encoding='utf-8').write(u)
print('patched')
