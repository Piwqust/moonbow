"""Dev server for the photo-finish lab. Serves the repository on 127.0.0.1 only and saves configs.

Run: python design/lab/photofinish/server.py [port]
Lab: http://localhost:<port>/design/lab/photofinish/
Save writes config.json (the keeper the first screen will import) and saved.json (every saved variant) here.
Nothing in the site or the player imports this folder.
"""
import json
import sys
from functools import partial
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

LAB = Path(__file__).resolve().parent
ROOT = LAB.parents[2]
SAVE_URL = "/__lab/photofinish/save"
MAX_BODY = 20_000


class Handler(SimpleHTTPRequestHandler):
    # Windows may map .js to text/plain in the registry, and the browser then refuses the module.
    extensions_map = {**SimpleHTTPRequestHandler.extensions_map, ".js": "text/javascript"}

    def end_headers(self):
        self.send_header("Cache-Control", "no-store")
        super().end_headers()

    def do_POST(self):
        if self.path != SAVE_URL:
            return self.send_error(404)
        # JSON only: another web page cannot send this content type without a preflight we never answer.
        if not self.headers.get("Content-Type", "").startswith("application/json"):
            return self.send_error(415)
        length = int(self.headers.get("Content-Length") or 0)
        if not 0 < length <= MAX_BODY:
            return self.send_error(413)
        try:
            config = json.loads(self.rfile.read(length))
        except ValueError:
            return self.send_error(400)
        if not isinstance(config, dict) or not isinstance(config.get("seed"), int):
            return self.send_error(400)

        saved_file = LAB / "saved.json"
        saved = json.loads(saved_file.read_text(encoding="utf-8")) if saved_file.exists() else []
        saved = [config] + [s for s in saved if s != config]
        for path, data in ((LAB / "config.json", config), (saved_file, saved)):
            path.write_text(json.dumps(data, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")

        body = json.dumps({"path": "design/lab/photofinish/config.json", "saved": saved}).encode()
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)


if __name__ == "__main__":
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 8742
    ThreadingHTTPServer(("127.0.0.1", port), partial(Handler, directory=str(ROOT))).serve_forever()
