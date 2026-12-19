"""Builds the Moonbow site in two languages: the home page (index.src.html, Russian, English through i18n_en.py)
and the inner pages (pages/<slug>.src.html, both languages in one file: <ru>…</ru><en>…</en> and {{ru||en}}).

  python build.py           out/: the whole site to open from disk (links end in index.html; the home page keeps its
                            pictures inline so WebGL can read them from file://)
  python build.py --dist    dist/ for the server: pictures as WebP files, the home script in app.js (the server's CSP
                            allows no inline script). Needs Pillow.

English is the main version (/), Russian at /ru/. The build fails if Cyrillic is left on an English page (the language
links aside) or if a page links to a page that does not exist.
"""
import base64, json, os, re, shutil, sys

here = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(here, 'pages'))
from i18n_en import PAIRS
from pages import PLAYER, OTHER, SLUGS, ICONS, name

SITE = 'https://moonbow.angleford.co/'
DIST = '--dist' in sys.argv
OUT = os.path.join(here, 'dist' if DIST else 'out')
read = lambda *p: open(os.path.join(here, *p), encoding='utf-8').read()
src_home = read('index.src.html')
sections = read('sections.js')
actions_all = json.load(open(os.path.join(here, 'actions.json'), encoding='utf-8'))
NAV_CSS, SHELL_CSS, SHELL = read('pages', '_nav.css'), read('pages', '_shell.css'), read('pages', '_shell.html')
HOME_PICS = {'en': ('modes-en', 'modes-m-en', 'keywords.en.json'), 'ru': ('modes', 'modes-m', 'keywords.json')}
CYR = re.compile(r'[А-Яа-яЁё][А-Яа-яЁё ,.!?«»-]*')


# ---------- languages and paths ----------
def bi(s, lang):
    """Keeps one language of <ru>…</ru><en>…</en> and {{ru||en}}."""
    drop = 'en' if lang == 'ru' else 'ru'
    s = re.sub(rf'<{drop}>.*?</{drop}>', '', s, flags=re.S)
    s = re.sub(rf'</?{lang}>', '', s)
    return re.sub(r'\{\{([^{}]*?)\|\|([^{}]*?)\}\}', lambda m: m.group(1 if lang == 'ru' else 2), s, flags=re.S)

def where(slug, lang):
    """The folder a page lives in, from the site root: '', 'video/', 'ru/', 'ru/video/'."""
    return ('ru/' if lang == 'ru' else '') + ('' if slug == 'home' else slug + '/')

def url(frm, to):
    """A relative link from one page folder to another; on disk it names index.html, since file:// lists folders."""
    p = '../' * frm.count('/') + to
    if not DIST: p += 'index.html'
    return p or './'

def resolve(s, slug, lang):
    """@slug links, %picture sources and {{ROOT}} for one page."""
    frm, root = where(slug, lang), '../' * where(slug, lang).count('/')
    def link(m):
        to, frag = m.group(1), m.group(2) or ''
        if to != 'home' and to not in SLUGS: raise SystemExit(f'{slug}: link to a page that does not exist: @{to}')
        return f'href="{url(frm, where(to, lang))}{frag}"'
    s = re.sub(r'href="@([a-z]+)(#[\w-]+)?"', link, s)
    def pic(m):
        n = m.group(1)
        for d in (lang, 'common'):
            if os.path.exists(os.path.join(here, 'pages', 'img', d, n)): return f'src="{root}img/p/{d}/{n}"'
        raise SystemExit(f'{slug}: no picture pages/img/{lang}/{n}')
    s = re.sub(r'src="%([\w.-]+)"', pic, s)
    return s.replace('{{ROOT}}', root)


# ---------- the shared chrome: nav and footer ----------
CHEV = '<svg viewBox="0 0 12 12" aria-hidden="true"><path d="m3 4.5 3 3 3-3"/></svg>'
WIN = '<svg viewBox="0 0 16 16" aria-hidden="true"><path fill="currentColor" d="M0 2.2 6.5 1.3v6.2H0zm7.3-1L16 0v7.5H7.3zM0 8.3h6.5v6.3L0 13.7zm7.3 0H16V16l-8.7-1.2z"/></svg>'

def nav(slug, lang):
    ru = lang == 'ru'
    cur = lambda s: ' aria-current="page"' if s == slug else ''
    items = ''.join(f'<li><a href="@{s}"{cur(s)}><span class="ic"><svg viewBox="0 0 24 24" aria-hidden="true">{ICONS[s]}</svg></span>'
                    f'<b>{r[0] if ru else r[1]}</b><span>{r[2] if ru else r[3]}</span></a></li>' for s, r in PLAYER.items())
    other = 'en' if ru else 'ru'
    return f'''<header class="nav" id="top"><a class="skip" href="#main">{'К содержимому' if ru else 'Skip to content'}</a><div class="nw">
    <a class="brand" href="@home"><img src="{{{{ROOT}}}}logo.png" alt="" width="26" height="26">Moonbow</a>
    <nav class="links" id="links" aria-label="{'Разделы сайта' if ru else 'Site'}">
      <button type="button" aria-expanded="false" aria-controls="mega">{'Плеер' if ru else 'The player'}{CHEV}</button>
      <div class="mega" id="mega"><div class="mw"><ul>{items}</ul>
        <div class="pic"><a href="@download" aria-label="{'Установка' if ru else 'Install'}"><img src="%nav.jpg" alt="" width="600" height="385" loading="lazy"></a>
        <p>{'Версия 0.8.0 от 19 декабря 2026. Около 52 МБ, без прав администратора.' if ru else 'Version 0.8.0 of 19 December 2026. About 52 MB, no administrator rights.'}</p></div></div></div>
      <a href="@download"{cur('download')}>{'Установка' if ru else 'Install'}</a><a href="@roadmap"{cur('roadmap')}>{'Планы' if ru else 'Roadmap'}</a>
      <a class="opt" href="@home#vs">{'Сравнение с VLC' if ru else 'vs VLC'}</a>
    </nav>
    <div class="end"><a href="{url(where(slug, lang), where(slug, other))}" hreflang="{other}" lang="{other}">{other.upper()}</a>
      <a href="https://github.com/Piwqust/moonbow">GitHub</a>
      <a class="btn" href="https://github.com/Piwqust/moonbow/releases/latest">{'Скачать' if ru else 'Download'}</a>
      <button class="menu-btn" type="button" aria-expanded="false" aria-controls="links" aria-label="{'Меню' if ru else 'Menu'}"><svg viewBox="0 0 24 24" aria-hidden="true"><path d="M4 8h16M4 16h16"/></svg></button></div>
  </div></header>'''

def foot(slug, lang):
    ru = lang == 'ru'
    other = 'en' if ru else 'ru'
    col = lambda title, links: f'<nav aria-label="{title}"><b>{title}</b>' + ''.join(f'<a href="{h}">{t}</a>' for h, t in links) + '</nav>'
    pages = list(PLAYER)
    return (f'<div class="foot">'
            f'<div class="fbrand"><img src="{{{{ROOT}}}}logo.png" alt="" width="34" height="34"><div><b>Moonbow</b><span>'
            f'{"Плеер для Windows 10 и 11. Бесплатно, GPL-3.0." if ru else "A media player for Windows 10 and 11. Free, GPL-3.0."}</span></div></div>'
            + col('Плеер' if ru else 'Player', [(f'@{s}', name(s, lang)) for s in pages[:5]])
            + col('Инструменты' if ru else 'Tools', [(f'@{s}', name(s, lang)) for s in pages[5:]])
            + col('Скачать' if ru else 'Download', [('@download', name('download', lang)), ('https://github.com/Piwqust/moonbow/releases/latest', 'Последняя версия' if ru else 'Latest release'),
                                                   ('https://github.com/Piwqust/moonbow/blob/main/CHANGELOG.md', 'Список изменений' if ru else 'Changelog'),
                                                   ('https://github.com/Piwqust/moonbow/blob/main/THIRD_PARTY_NOTICES.md#example-pictures', 'Авторы фото' if ru else 'Photo credits')])
            + col('Проект' if ru else 'Project', [('@roadmap', name('roadmap', lang)), ('https://github.com/Piwqust/moonbow', 'Исходный код' if ru else 'Source code'),
                                                 ('https://github.com/Piwqust/moonbow/issues', 'Сообщить об ошибке' if ru else 'Report a bug'),
                                                 (url(where(slug, lang), where(slug, other)), 'English' if ru else 'Русский')])
            + '</div>')

def alternates(slug):
    return '\n'.join([f'<link rel="alternate" hreflang="en" href="{SITE}{where(slug, "en")}">', f'<link rel="alternate" hreflang="ru" href="{SITE}{where(slug, "ru")}">',
                      f'<link rel="alternate" hreflang="x-default" href="{SITE}{where(slug, "en")}">'])

def no_cyrillic(name_, s):
    left = [m for m in CYR.findall(s) if m.strip() not in ('Русский',)]
    if left: raise SystemExit(f'{name_}: Cyrillic left on the English page: {sorted(set(left))[:12]}')


# ---------- the home page ----------
def home_actions(lang):
    kw = json.load(open(os.path.join(here, HOME_PICS[lang][2]), encoding='utf-8'))
    out = []
    for a in actions_all:
        key = a['key'].replace('Пробел', 'Space') if lang == 'en' else a['key']  # extract_actions.py keeps the Russian key names
        b = {'id': a['id'], 'key': key, 'name': a['name_en'] if lang == 'en' else a['name'], 'group': a['group_en'] if lang == 'en' else a['group']}
        if a['id'] in kw: b['kw'] = kw[a['id']]
        out.append(b)
    return out

def home_pictures(lang):
    res = []
    for folder, suffix in ((HOME_PICS[lang][0], ''), (HOME_PICS[lang][1], '_m')):
        for f in sorted(os.listdir(os.path.join(here, folder))):
            if f.endswith('.jpg'): res.append((f[:-4] + suffix, os.path.join(here, folder, f)))
    return res

def home(lang, images):
    s = src_home
    if lang == 'en':
        for a, b in PAIRS:
            if a not in s: raise SystemExit(f'en: source changed, not found: {a[:70]}')
            s = s.replace(a, b)
    s = s.replace('{{CANONICAL}}', SITE + where('home', lang)).replace('{{ALTERNATES}}', alternates('home'))
    s = s.replace('/*NAV_CSS*/', NAV_CSS).replace('<!--NAV-->', nav('home', lang)).replace('<!--FOOT-->', foot('home', lang))
    for ph, val in (('/*ACTIONS*/[]', json.dumps(home_actions(lang), ensure_ascii=False)), ('/*IMAGES*/{}', json.dumps(images)), ('/*SECTIONS_JS*/', sections)):
        assert ph in s, ph; s = s.replace(ph, val)
    for k in ('scopes', 'grade'):
        s = s.replace(f'src="modes/{k}.jpg" data-inline="{k}"', f'src="{images[k]}"')
    s = resolve(s, 'home', lang)
    if lang == 'en': no_cyrillic('en home', s)
    script = None
    if DIST:  # the server's CSP allows no inline script
        i = s.index('<script>\nconst ACTIONS'); j = s.index('</script>', i)
        script = s[i + len('<script>\n'):j]
        s = s[:i] + '<script src="app.js" defer></script>' + s[j + len('</script>'):]
    return s, script


# ---------- inner pages ----------
def part(s, pattern, slug):
    m = re.search(pattern, s, re.S)
    if not m: raise SystemExit(f'{slug}: the source has no {pattern[:30]}')
    return m.group(1)

def commands(lang):
    """Every command of the Ctrl+K search (actions.json), grouped as the player groups them."""
    groups = {}
    for a in home_actions(lang): groups.setdefault(a['group'], []).append(a)
    esc = lambda t: t.replace('&', '&amp;').replace('<', '&lt;').replace('"', '&quot;')
    def row(a):
        words = esc((a['name'] + ' ' + (a.get('kw') or '')).lower())
        key = f'<kbd>{esc(a["key"])}</kbd>' if a['key'] else ''
        return f'<li data-k="{words}"><span>{esc(a["name"])}</span>{key}</li>'
    # three columns, each group to the shortest one, so the list ends level instead of in ragged CSS columns
    cols = [[], [], []]
    size = lambda c: sum(len(items) + 1 for _, items in c)
    for g, items in sorted(groups.items(), key=lambda gi: -len(gi[1])): min(cols, key=size).append((g, items))
    group = lambda g, items: f'<details open><summary>{esc(g)} · {len(items)}</summary><ul>' + ''.join(map(row, items)) + '</ul></details>'
    return '<div class="cmds" id="cmds" data-ui>' + ''.join(
        '<div class="col">' + ''.join(group(g, items) for g, items in c) + '</div>' for c in cols) + '</div>'

def inner(slug, lang):
    src = bi(read('pages', slug + '.src.html'), lang).replace('<!--COMMANDS-->', commands(lang))
    s = SHELL
    for k, v in (('{{LANG}}', lang), ('{{TITLE}}', part(src, r'<title>(.*?)</title>', slug)), ('{{DESC}}', part(src, r'<meta name="description" content="(.*?)">', slug)),
                 ('{{CANONICAL}}', SITE + where(slug, lang)), ('{{ALTERNATES}}', alternates(slug)), ('{{OG_LOCALE}}', 'ru_RU' if lang == 'ru' else 'en_US'),
                 ('/*CSS*/', SHELL_CSS + NAV_CSS + part(src, r'<style>(.*?)</style>', slug)), ('<!--NAV-->', nav(slug, lang)),
                 ('<!--MAIN-->', part(src, r'(<main.*?</main>)', slug)), ('<!--CLOSE-->', part(src, r'<template id="close">(.*?)</template>', slug)),
                 ('<!--FOOT-->', foot(slug, lang))):
        s = s.replace(k, v)
    s = resolve(s, slug, lang)
    if lang == 'en': no_cyrillic(f'en {slug}', s)
    return s


# ---------- write ----------
def data_uri(path):
    return 'data:image/jpeg;base64,' + base64.b64encode(open(path, 'rb').read()).decode()

if os.path.isdir(OUT): shutil.rmtree(OUT, ignore_errors=True)  # a running server may keep the folder itself open
os.makedirs(OUT, exist_ok=True)
put = lambda rel, text: (os.makedirs(os.path.dirname(os.path.join(OUT, rel)) or OUT, exist_ok=True), open(os.path.join(OUT, rel), 'w', encoding='utf-8').write(text))

for lang in ('en', 'ru'):
    d = where('home', lang)
    if DIST:
        from PIL import Image
        imgdir = os.path.join(OUT, 'img', lang); os.makedirs(imgdir, exist_ok=True)
        imgs = {}
        for k, p in home_pictures(lang):
            Image.open(p).save(os.path.join(imgdir, k + '.webp'), quality=80, method=6)
            imgs[k] = f'{"../" * d.count("/")}img/{lang}/{k}.webp'
    else:
        imgs = {k: data_uri(p) for k, p in home_pictures(lang)}
    html, script = home(lang, imgs)
    put(d + 'index.html', html)
    if script: put(d + 'app.js', script)
    for slug in SLUGS:
        if os.path.exists(os.path.join(here, 'pages', slug + '.src.html')):
            put(where(slug, lang) + 'index.html', inner(slug, lang))

shutil.copytree(os.path.join(here, 'pages', 'img'), os.path.join(OUT, 'img', 'p'), dirs_exist_ok=True)
shutil.copytree(os.path.join(here, 'assets'), os.path.join(OUT, 'assets'), dirs_exist_ok=True)
for f in ('logo.png', 'og.png', 'Onest-Variable.woff2', 'frame.jpg', '404.html', 'robots.txt', 'site.js', 'head.js'):
    shutil.copy(os.path.join(here, f), OUT)

built = ['home'] + [s for s in SLUGS if os.path.exists(os.path.join(here, 'pages', s + '.src.html'))]
alt = lambda s: ''.join(f'<xhtml:link rel="alternate" hreflang="{l}" href="{SITE}{where(s, l)}"/>' for l in ('en', 'ru'))
put('sitemap.xml', '<?xml version="1.0" encoding="UTF-8"?>\n<urlset xmlns="http://www.sitemaps.org/schemas/sitemap/0.9" xmlns:xhtml="http://www.w3.org/1999/xhtml">\n'
    + ''.join(f'  <url><loc>{SITE}{where(s, l)}</loc>{alt(s)}</url>\n' for s in built for l in ('en', 'ru')) + '</urlset>\n')
total = sum(os.path.getsize(os.path.join(r, f)) for r, _, fs in os.walk(OUT) for f in fs)
print(f'{os.path.basename(OUT)}/: {len(built)} pages x 2 languages, {round(total / 1e6, 2)} MB')
