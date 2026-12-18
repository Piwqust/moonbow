"""Makes the example pictures the app shows: res/images/onboarding.jpg and res/images/subtitle-frame.jpg.

They are frames of Blender's open movies and Ohara Koson's prints, never generated pictures; whose they are is in
THIRD_PARTY_NOTICES.md. Put the files named below (Wikimedia Commons, 1280 px wide) into one folder and pass it.
The meters and the scopes are our own screenshots (site/shots-raw).
"""
import pathlib
import sys

from PIL import Image

root = pathlib.Path(__file__).resolve().parents[2]
src = pathlib.Path(sys.argv[1])
sheet = Image.new("RGB", (1260, 735))


def put(img, box, at, size):  # box: left, top, width of the cut, in widths of the picture
    w, h = size
    left, top, width = (v * img.width for v in box)
    sheet.paste(img.resize(size, Image.LANCZOS, (left, top, left + width, top + width * h / w)), at)


def load(name):
    return Image.open(src / f"{name}.jpg").convert("RGB")


films = {
    "bbb6": (0.0, 0.0, 1.0),          # Big Buck Bunny: BBB-Bunny.png
    "cam2": (0.02, 0.02, 0.96),       # Caminandes 3: ... Koro and Oti share more food to eat at night.png
    "cos4": (0.13, 0.0, 0.77),        # Cosmos Laundromat: Franck the caterpillar.jpg
}
covers = {
    "k_rabbits": (0.12, 0.28, 0.78),  # Konijnen bij volle maan, RP-P-2001-735.jpg
    "k_crows": (0.41, 0.125, 0.385),  # Kraaien bij volle maan, RP-P-1999-389.jpg
    "k_king": (0.21, 0.28, 0.607),    # IJsvogel in de sneeuw, RP-P-2000-348.jpg
    "k_goose": (0.24, 0.05, 0.47),    # Gans bij volle maan, RP-P-1999-503.jpg
    "k_ducks": (0.31, 0.045, 0.46),   # Twee eenden bij volle maan, RP-P-1999-520.jpg
    "k_monkey2": (0.18, 0.08, 0.64),  # Aap op boomtak, RP-P-1999-442.jpg
}
for i, (name, box) in enumerate(films.items()):
    put(load(name), box, (i * 420, 0), (420, 227))
for i, (name, box) in enumerate(covers.items()):
    put(load(name), box, (i * 200, 227), (200, 200))
for i, name in enumerate(("meters.png", "scopes.png")):
    shot = Image.open(root / "site/shots-raw" / name).convert("RGB")
    put(shot, (0, 0, 1), (i * 420, 427), (420, min(308, round(420 * shot.height / shot.width))))
sheet.save(root / "res/images/onboarding.jpg", quality=86, optimize=True)
load("cam2").save(root / "res/images/subtitle-frame.jpg", quality=84, optimize=True)
for name in ("onboarding", "subtitle-frame"):
    print(name, (root / f"res/images/{name}.jpg").stat().st_size)
