"""index.src.html -> index.html: inlines the command list, the mode screenshots (as data URIs, so WebGL can read
them when the page is opened from disk) and sections.js."""
import base64, json, os
here = os.path.dirname(os.path.abspath(__file__))
src = open(os.path.join(here, 'index.src.html'), encoding='utf-8').read()
actions = json.load(open(os.path.join(here, 'actions.json'), encoding='utf-8'))
kw = json.load(open(os.path.join(here, 'keywords.json'), encoding='utf-8'))
for a in actions:
    if a['id'] in kw:
        a['kw'] = kw[a['id']]
images = {}
for f in sorted(os.listdir(os.path.join(here, 'modes'))):
    if f.endswith('.jpg'):
        images[f[:-4]] = 'data:image/jpeg;base64,' + base64.b64encode(open(os.path.join(here, 'modes', f), 'rb').read()).decode()
for f in sorted(os.listdir(os.path.join(here, 'modes-m'))):
    if f.endswith('.jpg'):
        images[f[:-4] + '_m'] = 'data:image/jpeg;base64,' + base64.b64encode(open(os.path.join(here, 'modes-m', f), 'rb').read()).decode()
out = src
for ph, val in [('/*ACTIONS*/[]', json.dumps(actions, ensure_ascii=False)), ('/*IMAGES*/{}', json.dumps(images)),
                ('/*SECTIONS_JS*/', open(os.path.join(here, 'sections.js'), encoding='utf-8').read())]:
    assert ph in out, ph
    out = out.replace(ph, val)
for k in ('scopes', 'grade'):
    out = out.replace(f'src="modes/{k}.jpg" data-inline="{k}"', f'src="{images[k]}"')
open(os.path.join(here, 'index.html'), 'w', encoding='utf-8').write(out)
print('index.html', round(len(out) / 1e6, 2), 'MB,', len(actions), 'actions,', len(images), 'images')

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
