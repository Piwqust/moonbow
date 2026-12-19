"""Makes the example pictures the app shows: res/images/onboarding.jpg and res/images/subtitle-frame.jpg.

They are real photos and old prints, never generated pictures: site/shots-tools/stills.json says whose, and
fetch-stills.py beside it gets them. The meters and the scopes are our own screenshots (site/shots-raw).
"""
import pathlib
import tempfile

from PIL import Image

root = pathlib.Path(__file__).resolve().parents[2]
src = pathlib.Path(tempfile.gettempdir()) / "moonbow-site2" / "stills"
sheet = Image.new("RGB", (1260, 735))


def put(img, box, at, size):  # box: left, top, width of the cut, in widths of the picture
    w, h = size
    left, top, width = (v * img.width for v in box)
    sheet.paste(img.resize(size, Image.LANCZOS, (left, top, left + width, top + width * h / w)), at)


def load(name):
    return Image.open(src / f"{name}.jpg").convert("RGB")


films = {
    "cabin": (0.0, 0.11, 1.0),
    "manul": (0.1, 0.12, 0.8),
    "moonbow": (0.0, 0.05, 1.0),
}
covers = {
    "k_rabbits": (0.12, 0.28, 0.78),
    "k_crows": (0.41, 0.125, 0.385),
    "k_king": (0.21, 0.28, 0.607),
    "k_goose": (0.24, 0.05, 0.47),
    "k_ducks": (0.31, 0.045, 0.46),
    "k_monkey2": (0.18, 0.08, 0.64),
}
for i, (name, box) in enumerate(films.items()):
    put(load(name), box, (i * 420, 0), (420, 227))
for i, (name, box) in enumerate(covers.items()):
    put(load(name), box, (i * 200, 227), (200, 200))
for i, name in enumerate(("meters.png", "scopes.png")):
    shot = Image.open(root / "site/shots-raw" / name).convert("RGB")
    put(shot, (0, 0, 1), (i * 420, 427), (420, min(308, round(420 * shot.height / shot.width))))
sheet.save(root / "res/images/onboarding.jpg", quality=86, optimize=True)
cabin = load("cabin")
height = round(cabin.width * 9 / 16)
low = round((cabin.height - height) * 0.85)
cabin.resize((1280, 720), Image.LANCZOS, (0, low, cabin.width, low + height)).save(root / "res/images/subtitle-frame.jpg", quality=86, optimize=True)
for name in ("onboarding", "subtitle-frame"):
    print(name, (root / f"res/images/{name}.jpg").stat().st_size)
