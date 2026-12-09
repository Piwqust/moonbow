"""Pictures of the inner pages, from the real window captures in shots-raw/ (Russian) and shots-raw-en/ (English):
whole windows at 1600 px and close-ups cut from them, as JPEG in pages/img/<lang>/. Needs Pillow.
    python make-page-pictures.py
The captures are made by shots-tools/ (see README.md); a crop box is in the capture's own pixels (2542 x 1631 for a
window at 1280 x 800 DIP and 200 %)."""
import os
from PIL import Image

here = os.path.dirname(os.path.abspath(__file__))
SRC = {'ru': 'shots-raw', 'en': 'shots-raw-en'}

# name: (capture, crop box or None for the whole window, width)
PICS = {
    'nav': ('library-home', None, 600),
    'hero': ('hero', None, 1600),
    'seek': ('player-seek', None, 1600),
    'stats': ('player-stats', None, 1600),
    'library': ('library-home', None, 1600),
    'series': ('series', None, 1600),
    'album': ('album', None, 1600),
    'music': ('music-lyrics', None, 1600),
    'meters': ('meters', None, 1600),
    'subtitles': ('subtitles', None, 1600),
    'subsettings': ('settings', None, 1600),
    'palette': ('palette', None, 1600),
    'falsecolor': ('falsecolor', None, 1600),
    'scopes': ('scopes', None, 1600),
    'grade': ('grade', None, 1600),
    'dark': ('home-dark', None, 1600),
    'light': ('home-light', None, 1600),
    'oled': ('home-oled', None, 1600),
    'contrast': ('home-contrast', None, 1600),
    'sepia': ('home-sepia', None, 1600),
    'torrent': ('torrent', None, 1600),
}

def make(lang):
    out = os.path.join(here, 'pages', 'img', lang); os.makedirs(out, exist_ok=True)
    for name, (cap, box, w) in PICS.items():
        im = Image.open(os.path.join(here, SRC[lang], cap + '.png')).convert('RGB')
        if box: im = im.crop(box)
        if im.width > w: im = im.resize((w, round(im.height * w / im.width)), Image.LANCZOS)
        im.save(os.path.join(out, name + '.jpg'), quality=84, optimize=True, progressive=True)
    print(lang, len(PICS), 'pictures')

for lang in SRC: make(lang)
