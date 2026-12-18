"""Puts the app's font, icons and stills into page.tpl.html and builds ../2026-12-19-onboarding.html with house-ui."""
import base64
import json
import pathlib
import subprocess
import sys

here = pathlib.Path(__file__).parent
root = here.parents[2]
b64 = lambda p: base64.b64encode(p.read_bytes()).decode()
t = (here / "page.tpl.html").read_text("utf-8")
t = t.replace("/*FONT*/", "data:font/woff2;base64," + b64(root / "site/Onest-Variable.woff2"))
t = t.replace("/*IMG*/{}", json.dumps({p.stem: "data:image/jpeg;base64," + b64(p) for p in here.glob("*.jpg")}))
t = t.replace("/*ICONS*/{}", (here / "icons.json").read_text("utf-8"))
src = here.parent / "2026-12-19-onboarding.src.html"
src.write_text(t, "utf-8")
kit = pathlib.Path.home() / ".agents/skills/house-ui/build.py"
code = subprocess.run([sys.executable, "-X", "utf8", str(kit), str(src), "--check"]).returncode
src.unlink()  # the template is the source
sys.exit(code)
