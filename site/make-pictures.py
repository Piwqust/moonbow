"""shots-raw*/ (PNG captures from shots-tools/) -> the page's pictures: modes*/ at 1600 px for desktop and
modes-m*/ as 4:5 phone crops. Run after re-shooting: python make-pictures.py [en|ru] (default both)."""
import os, sys
from PIL import Image

here = os.path.dirname(os.path.abspath(__file__))
# page key: (capture name, x of the phone crop in the 2542 px capture)
SHOTS = {'film': ('hero', 620), 'series': ('series', 400), 'music': ('music-lyrics', 380), 'subtitles': ('subtitles', 1230),
         'colorist': ('falsecolor', 700), 'library': ('home-dark', 40), 'light': ('home-light', 40), 'oled': ('home-oled', 40),
         'contrast': ('home-contrast', 40), 'sepia': ('home-sepia', 40)}

def build(lang):
    raw = os.path.join(here, 'shots-raw' + ('-en' if lang == 'en' else ''))
    desk = os.path.join(here, 'modes' + ('-en' if lang == 'en' else ''))
    phone = os.path.join(here, 'modes-m' + ('-en' if lang == 'en' else ''))
    os.makedirs(desk, exist_ok=True); os.makedirs(phone, exist_ok=True)
    for key, (name, x0) in SHOTS.items():
        im = Image.open(os.path.join(raw, name + '.png')).convert('RGB')
        im.resize((1600, 1027), Image.LANCZOS).save(os.path.join(desk, key + '.jpg'), quality=82)
        w, h = im.size; cw = int(h * 4 / 5); x0 = min(x0, w - cw)
        im.crop((x0, 0, x0 + cw, h)).resize((880, 1100), Image.LANCZOS).save(os.path.join(phone, key + '.jpg'), quality=78)
    for key in ('scopes', 'grade'):
        im = Image.open(os.path.join(raw, key + '.png')).convert('RGB')
        im.resize((900, round(im.height * 900 / im.width)), Image.LANCZOS).save(os.path.join(desk, key + '.jpg'), quality=82)
    print(lang, 'pictures done')

for lang in (sys.argv[1:] or ['en', 'ru']):
    build(lang)
