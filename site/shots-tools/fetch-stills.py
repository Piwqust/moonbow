"""Fetches the photos, prints and clips of stills.json from Wikimedia Commons into %TEMP%\\moonbow-site2\\stills.

make-media.mjs builds the demo library from them, tools/dev/example-pictures.py the pictures inside Moonbow. Every file
there is public domain, CC0 or CC BY (never share-alike, never a generated picture); THIRD_PARTY_NOTICES.md lists them.
"""
import json
import pathlib
import tempfile
import time
import urllib.error
import urllib.parse
import urllib.request

here = pathlib.Path(__file__).resolve().parent
out = pathlib.Path(tempfile.gettempdir()) / "moonbow-site2" / "stills"
out.mkdir(parents=True, exist_ok=True)


def get(url):
    while True:
        try:
            request = urllib.request.Request(url, headers={"User-Agent": "stills-fetch/1.0"})
            return urllib.request.urlopen(request, timeout=120).read()
        except urllib.error.HTTPError as e:
            if e.code != 429:
                raise
            time.sleep(int(e.headers.get("Retry-After") or 20) + 1)


stills = json.loads((here / "stills.json").read_text("utf-8"))
for key, s in stills.items():
    if "url" in s and not list(out.glob(key + ".*")):  # better at the source than the copy on Commons
        (out / (key + pathlib.PurePosixPath(s["url"]).suffix)).write_bytes(get(s["url"]))
missing = {f"File:{s['file']}": key for key, s in stills.items() if not list(out.glob(key + ".*"))}
if missing:
    query = urllib.parse.urlencode({"action": "query", "format": "json", "titles": "|".join(missing), "prop": "imageinfo",
                                    "iiprop": "url", "iiurlwidth": 1920})
    for page in json.loads(get("https://commons.wikimedia.org/w/api.php?" + query))["query"]["pages"].values():
        info = page["imageinfo"][0]
        suffix = pathlib.PurePosixPath(urllib.parse.urlparse(info["url"]).path).suffix
        clip = suffix in (".webm", ".ogv")
        name = missing[page["title"]] + (suffix if clip else ".jpg")
        (out / name).write_bytes(get(info["url"] if clip else info["thumburl"]))
        print(name, (out / name).stat().st_size // 1024, "KB", flush=True)
        time.sleep(2)
print(len(stills), "stills in", out)
