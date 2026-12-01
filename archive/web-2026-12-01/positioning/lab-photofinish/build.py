"""Packs the lab into photofinish.html, one file that opens from disk by double click.

Run after changing index.html, render.js or the frames: python design/lab/photofinish/build.py
"""
import base64
import re
from pathlib import Path

LAB = Path(__file__).resolve().parent
ROOT = LAB.parents[2]


def data_uri(path, mime):
    return f"data:{mime};base64," + base64.b64encode(path.read_bytes()).decode()


page = (LAB / "index.html").read_text(encoding="utf-8")
module = (LAB / "render.js").read_text(encoding="utf-8")

# A file:// page cannot import a module, so render.js goes inside the page, wrapped to keep its names apart.
match = re.search(r"^import \{(?P<names>[^}]+)\} from './render\.js';\n", page, re.M)
assert match, "index.html no longer imports render.js the expected way"
names = match.group("names").strip()
inlined = "const {" + f" {names} " + "} = (() => {\n" + re.sub(r"^export ", "", module, flags=re.M) + f"\nreturn {{ {names} }};\n}})();\n"
page = page[: match.start()] + inlined + page[match.end():]

assets = {key: data_uri(LAB / "frames" / f"{key}.jpg", "image/jpeg") for key in ("lighthouse", "surfer", "storm", "pier", "comet")}
frames_js = ", ".join(f'{k}: "{v}"' for k, v in assets.items())
boot = (f'<script>window.PF_ASSETS = {{ font: "{data_uri(ROOT / "res/fonts/Onest-Variable.ttf", "font/ttf")}", '
        f"frames: {{ {frames_js} }} }};</script>\n")
marker = '<script type="module">'
assert page.count(marker) == 1
page = page.replace(marker, boot + marker)

out = LAB / "photofinish.html"
out.write_text(page, encoding="utf-8", newline="\n")
print(f"{out.name}: {out.stat().st_size // 1024} KB")
