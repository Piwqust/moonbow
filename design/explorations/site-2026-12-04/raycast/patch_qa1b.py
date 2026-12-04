"""awwwards QA pass 1b: the bow fits a portrait screen, head tags, image sizes, 404, robots, sitemap."""
import os
here = os.path.dirname(os.path.abspath(__file__))
p = os.path.join(here, 'index.src.html')
s = open(p, encoding='utf-8').read()

def rep(a, b):
    global s
    assert a in s, 'missing: ' + a[:80]
    s = s.replace(a, b, 1)

# the bow keeps its top at the same height, its radius follows the screen's shape
rep("vec2 c=vec2(0.,-.5); float r=1.06+.004*sin(T*.3);",
    "float k=clamp(asp,.42,1.); float r=(.38+.68*k)+.004*sin(T*.3); vec2 c=vec2(0.,.56-r);")

SITE = 'https://moonbow.angleford.co/'
rep('<meta name="theme-color" content="#07080B">', f'''<meta name="theme-color" content="#07080B">
<link rel="canonical" href="{SITE}">
<meta property="og:type" content="website">
<meta property="og:url" content="{SITE}">
<meta property="og:title" content="Moonbow: плеер для Windows, который заменит VLC">
<meta property="og:description" content="Фильмы, сериалы, музыка, торренты и субтитры в одном окне. Бесплатно, с открытым кодом.">
<meta property="og:image" content="{SITE}og.png">
<meta name="twitter:card" content="summary_large_image">
<script type="application/ld+json">{{"@context":"https://schema.org","@type":"SoftwareApplication","name":"Moonbow","operatingSystem":"Windows 10, Windows 11","applicationCategory":"MultimediaApplication","offers":{{"@type":"Offer","price":"0","priceCurrency":"RUB"}},"license":"https://www.gnu.org/licenses/gpl-3.0.html","url":"{SITE}"}}</script>''')
rep('<img src="logo.png" alt="">', '<img src="logo.png" alt="" width="26" height="26">')
s = s.replace('src="" data-fb="library">', 'src="" data-fb="library" width="1600" height="1027">')
rep('<img class="float l" alt="" src="modes/scopes.jpg" data-inline="scopes">', '<img class="float l" alt="" src="modes/scopes.jpg" data-inline="scopes" width="900" height="627">')
rep('<img class="float r" alt="" src="modes/grade.jpg" data-inline="grade">', '<img class="float r" alt="" src="modes/grade.jpg" data-inline="grade" width="900" height="422">')
open(p, 'w', encoding='utf-8').write(s)

j = os.path.join(here, 'build.py')
b = open(j, encoding='utf-8').read()
b = b.replace("src=\"modes/{k}.jpg\" data-inline=\"{k}\"'", "src=\"modes/{k}.jpg\" data-inline=\"{k}\"'")
open(j, 'w', encoding='utf-8').write(b)

open(os.path.join(here, 'robots.txt'), 'w', encoding='utf-8').write(f'User-agent: *\nAllow: /\nSitemap: {SITE}sitemap.xml\n')
open(os.path.join(here, 'sitemap.xml'), 'w', encoding='utf-8').write(
    f'<?xml version="1.0" encoding="UTF-8"?>\n<urlset xmlns="http://www.sitemaps.org/schemas/sitemap/0.9"><url><loc>{SITE}</loc><lastmod>2026-12-04</lastmod></url></urlset>\n')
open(os.path.join(here, '404.html'), 'w', encoding='utf-8').write('''<!doctype html>
<html lang="ru">
<head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">
<title>Такой страницы нет · Moonbow</title><meta name="description" content="Страница не найдена. Вернитесь на главную Moonbow.">
<meta name="robots" content="noindex"><link rel="icon" href="logo.png">
<style>
  @font-face { font-family: 'Onest'; src: url('Onest-Variable.ttf') format('truetype'); font-weight: 100 900; }
  html, body { margin: 0; height: 100%; background: #07080B; color: #F3F3F5; font-family: 'Onest', 'Segoe UI', sans-serif; }
  main { min-height: 100%; display: grid; place-items: center; text-align: center; padding: 24px; box-sizing: border-box;
    background: radial-gradient(circle at 50% 120%, transparent 52%, rgba(255,214,190,.16) 55%, rgba(205,240,226,.14) 57%, rgba(190,214,255,.16) 59%, transparent 62%); }
  h1 { font-size: clamp(40px, 5vw, 64px); letter-spacing: -0.035em; margin: 0 0 14px; font-weight: 640; }
  p { color: #9B9CA4; font-size: 18px; margin: 0 0 28px; }
  a { display: inline-block; background: #F3F3F5; color: #0B0C10; text-decoration: none; font-weight: 560; padding: 13px 20px; border-radius: 9px; transition: transform .2s; }
  a:hover { transform: translateY(-2px); } a:focus-visible { outline: 2px solid #fff; outline-offset: 3px; }
</style></head>
<body><main><div><h1>Такой страницы нет</h1><p>Ссылка устарела или в адресе опечатка.</p><a href="./">На главную Moonbow</a></div></main></body>
</html>
''')
print('patched')
