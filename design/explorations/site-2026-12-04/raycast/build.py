"""Builds the Moonbow site in two languages from index.src.html (Russian source; English through i18n_en.py).

  python build.py           index.html (English) and index.ru.html: everything inline, they open from disk
  python build.py --dist    dist/ for the server: English at /, Russian at /ru/, pictures as WebP files and the
                            script in app.js (so the server's CSP needs no inline-script hash)

English is the main version. The build fails if Cyrillic is left on the English page (the language link aside).
"""
import base64, json, os, re, shutil, sys
from i18n_en import PAIRS

here = os.path.dirname(os.path.abspath(__file__))
SITE = 'https://moonbow.angleford.co/'
src = open(os.path.join(here, 'index.src.html'), encoding='utf-8').read()
sections = open(os.path.join(here, 'sections.js'), encoding='utf-8').read()
actions_all = json.load(open(os.path.join(here, 'actions.json'), encoding='utf-8'))
LANG = {
    'en': dict(modes='modes-en', modes_m='modes-m-en', kw='keywords.en.json', url=SITE, other='ru', other_label='RU', other_name='Русский'),
    'ru': dict(modes='modes', modes_m='modes-m', kw='keywords.json', url=SITE + 'ru/', other='en', other_label='EN', other_name='English'),
}

def actions(lang):
    kw = json.load(open(os.path.join(here, LANG[lang]['kw']), encoding='utf-8'))
    out = []
    for a in actions_all:
        b = {'id': a['id'], 'key': a['key'], 'name': a['name_en'] if lang == 'en' else a['name'], 'group': a['group_en'] if lang == 'en' else a['group']}
        if a['id'] in kw: b['kw'] = kw[a['id']]
        out.append(b)
    return out

def pictures(lang):
    """[(key, path)] for the window shots of one language: desktop and the phone crops (key_m)."""
    L = LANG[lang]; res = []
    for folder, suffix in ((L['modes'], ''), (L['modes_m'], '_m')):
        for f in sorted(os.listdir(os.path.join(here, folder))):
            if f.endswith('.jpg'): res.append((f[:-4] + suffix, os.path.join(here, folder, f)))
    return res

def page(lang, other_href):
    L = LANG[lang]; s = src
    alt = '\n'.join([f'<link rel="alternate" hreflang="en" href="{SITE}">', f'<link rel="alternate" hreflang="ru" href="{SITE}ru/">',
                     f'<link rel="alternate" hreflang="x-default" href="{SITE}">'])
    for a, b in (('{{CANONICAL}}', L['url']), ('{{ALTERNATES}}', alt), ('{{OTHER_HREF}}', other_href), ('{{OTHER_LANG}}', L['other']),
                 ('{{OTHER_LABEL}}', L['other_label']), ('{{OTHER_NAME}}', L['other_name'])):
        s = s.replace(a, b)
    if lang == 'en':
        for a, b in PAIRS:
            if a not in s: raise SystemExit(f'en: source changed, not found: {a[:70]}')
            s = s.replace(a, b)
        left = [m for m in re.findall(r'[А-Яа-яЁё][А-Яа-яЁё ,.!?«»-]*', s) if m.strip() != 'Русский']
        if left: raise SystemExit(f'en: Cyrillic left on the English page: {sorted(set(left))[:12]}')
    return s

def fill(s, lang, images, script_mode, prefix=''):
    """script_mode 'inline': everything in the page; otherwise the file name of the external script."""
    script = None
    for ph, val in (('/*ACTIONS*/[]', json.dumps(actions(lang), ensure_ascii=False)), ('/*IMAGES*/{}', json.dumps(images)), ('/*SECTIONS_JS*/', sections)):
        assert ph in s, ph; s = s.replace(ph, val)
    if script_mode != 'inline':
        i = s.index('<script>\nconst ACTIONS'); j = s.index('</script>', i)
        script = s[i + len('<script>\n'):j]
        s = s[:i] + f'<script src="{script_mode}" defer></script>' + s[j + len('</script>'):]
    for k in ('scopes', 'grade'):
        s = s.replace(f'src="modes/{k}.jpg" data-inline="{k}"', f'src="{images[k]}"')
    if prefix:
        for a in ('href="logo.png"', 'src="logo.png"', "url('Onest-Variable.woff2')", 'href="Onest-Variable.woff2"', "url('frame.jpg')"):
            s = s.replace(a, a.replace('logo.png', prefix + 'logo.png').replace('Onest-Variable.woff2', prefix + 'Onest-Variable.woff2').replace('frame.jpg', prefix + 'frame.jpg'))
    return s, script

def data_uri(path):
    return 'data:image/jpeg;base64,' + base64.b64encode(open(path, 'rb').read()).decode()

# ---------- disk: two single files ----------
for lang, name, other in (('en', 'index.html', 'index.ru.html'), ('ru', 'index.ru.html', 'index.html')):
    imgs = {k: data_uri(p) for k, p in pictures(lang)}
    html, _ = fill(page(lang, other), lang, imgs, 'inline')
    open(os.path.join(here, name), 'w', encoding='utf-8').write(html)
    print(name, round(len(html) / 1e6, 2), 'MB')

# ---------- dist: the server folder ----------
if '--dist' in sys.argv:
    from PIL import Image
    dist = os.path.join(here, 'dist')
    if os.path.isdir(dist): shutil.rmtree(dist, ignore_errors=True)  # a running server may keep the folder itself open
    os.makedirs(os.path.join(dist, 'ru'), exist_ok=True)
    for lang, folder, other, prefix in (('en', dist, 'ru/', ''), ('ru', os.path.join(dist, 'ru'), '../', '../')):
        imgdir = os.path.join(dist, 'img', lang); os.makedirs(imgdir, exist_ok=True)
        urls = {}
        for k, p in pictures(lang):
            Image.open(p).save(os.path.join(imgdir, k + '.webp'), quality=80, method=6)
            urls[k] = f'{prefix}img/{lang}/{k}.webp'
        html, script = fill(page(lang, other), lang, urls, 'app.js', prefix)
        open(os.path.join(folder, 'index.html'), 'w', encoding='utf-8').write(html)
        open(os.path.join(folder, 'app.js'), 'w', encoding='utf-8').write(script)
    Image.open(os.path.join(here, 'frame.jpg')).save(os.path.join(dist, 'frame.jpg'), quality=82)
    for f in ('logo.png', 'og.png', 'Onest-Variable.woff2', '404.html', 'robots.txt', 'sitemap.xml'):
        shutil.copy(os.path.join(here, f), dist)
    total = sum(os.path.getsize(os.path.join(r, f)) for r, _, fs in os.walk(dist) for f in fs)
    print('dist/:', round(os.path.getsize(os.path.join(dist, 'index.html')) / 1e3), 'KB html (en),', round(total / 1e6, 2), 'MB in all')
