"""What happens to playback when a network stream drops?

A local server serves a tone three ways and cuts the first connection(s) half way:
  /radio  an endless stream with no length (the way internet radio comes), closed cleanly after a few seconds
  /reset  the same stream, but the connection is reset (the network went away)
  /file   a file with a length and byte ranges, reset after 40 %

First libmpv alone plays each (vo=null, ao=null: nothing is shown or heard) and the table says what it did by
itself. With --app the script then starts an invisible Moonbow (--automation, volume 0) four times: on a station
("openlive", what the Radio pages do) whose first two connections are cut, on /late (cut, then refused twice with a
503, then serving: the retries after a failed open), on a station with a file queued after it (it must be opened
again, not skipped), and on the same stream opened with plain "open" (not a station: it must be left alone).
    /late   a radio that is cut and then still down for a while

    py -3.12 tools/dev/stream-drop-check.py [--app build\\Moonbow.exe] [--ffmpeg C:\\path\\ffmpeg.exe]

Exit code 1 when a file that states its size does not play to its end, or when the Moonbow case fails.
"""
import argparse
import ctypes
import os
import re
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time
from ctypes import POINTER, c_char_p, c_double, c_int, c_uint64, c_void_p
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
TONE_SECONDS = 30
CUT_AFTER = 5.0  # seconds of a radio connection before it is cut


class Event(ctypes.Structure):
    _fields_ = [("event_id", c_int), ("error", c_int), ("reply_userdata", c_uint64), ("data", c_void_p)]


class EndFile(ctypes.Structure):
    _fields_ = [("reason", c_int), ("error", c_int)]


EV_NONE, EV_END_FILE = 0, 7
END_REASONS = {0: "eof", 2: "stop", 3: "quit", 4: "error", 5: "redirect"}


class Server:
    """Serves one tone; the first `cuts` connections to each path are cut half way."""

    def __init__(self, data, cuts=1):
        self.data, self.cuts, self.counts, self.lock = data, cuts, {}, threading.Lock()
        outer = self

        class Handler(BaseHTTPRequestHandler):
            protocol_version = "HTTP/1.0"  # a body without a length runs to the end of the connection

            def log_message(self, format, *args):  # silence the request log
                pass

            def do_GET(self):
                with outer.lock:
                    n = outer.counts[self.path] = outer.counts.get(self.path, 0) + 1
                try:
                    if self.path in ("/radio", "/reset"):
                        outer.radio(self, n, reset=self.path == "/reset")
                    elif self.path == "/file":
                        outer.file(self, n)
                    elif self.path == "/late":
                        outer.late(self, n)
                    else:
                        self.send_error(404)
                except OSError:
                    pass

        self.httpd = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        self.port = self.httpd.server_address[1]
        threading.Thread(target=self.httpd.serve_forever, daemon=True).start()

    @staticmethod
    def cut(h, reset):
        h.wfile.flush()
        if reset:
            h.connection.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack("ii", 1, 0))
            h.connection.close()
        else:
            h.connection.shutdown(socket.SHUT_RDWR)

    def radio(self, h, n, reset):
        h.send_response(200)
        h.send_header("Content-Type", "audio/mpeg")
        h.end_headers()
        began, data = time.time(), self.data
        h.wfile.write(data[:30000])  # a burst, as radio servers send to fill the player's buffer
        pos = 30000
        while True:
            if n <= self.cuts and time.time() - began > CUT_AFTER:
                return self.cut(h, reset)
            h.wfile.write(data[pos:pos + 1500])
            pos = pos + 1500 if pos + 3000 < len(data) else 0  # the tone repeats for as long as anyone listens
            time.sleep(0.2)  # 7.5 KB/s against the 6 KB/s the tone needs

    def late(self, h, n, refusals=2):
        """A radio that is cut and then still down for a while: the first connection is cut, the next `refusals` are
        answered 503 (the open fails), after that it serves again."""
        if 2 <= n <= 1 + refusals:
            return h.send_error(503)
        self.radio(h, 1 if n == 1 else 99, reset=False)

    def file(self, h, n):
        total, start = len(self.data), 0
        m = re.match(r"bytes=(\d+)-", h.headers.get("Range") or "")
        if m:
            start = int(m.group(1))
            h.send_response(206)
            h.send_header("Content-Range", f"bytes {start}-{total - 1}/{total}")
        else:
            h.send_response(200)
        h.send_header("Content-Type", "audio/mpeg")
        h.send_header("Accept-Ranges", "bytes")
        h.send_header("Content-Length", str(total - start))
        h.end_headers()
        body = self.data[start:]
        if n <= self.cuts and start == 0:
            h.wfile.write(body[: int(total * 0.4)])
            return self.cut(h, reset=True)
        h.wfile.write(body)


class Mpv:
    def __init__(self, dll, options):
        os.add_dll_directory(os.path.dirname(dll))
        d = self.d = ctypes.CDLL(dll)
        d.mpv_create.restype = c_void_p
        d.mpv_get_property_string.restype = c_char_p
        d.mpv_get_property_string.argtypes = [c_void_p, c_char_p]
        d.mpv_set_option_string.argtypes = [c_void_p, c_char_p, c_char_p]
        d.mpv_wait_event.restype = POINTER(Event)
        d.mpv_wait_event.argtypes = [c_void_p, c_double]
        d.mpv_command.argtypes = [c_void_p, POINTER(c_char_p)]
        d.mpv_initialize.argtypes = [c_void_p]
        d.mpv_terminate_destroy.argtypes = [c_void_p]
        self.h = d.mpv_create()
        for k, v in options.items():
            d.mpv_set_option_string(self.h, k.encode(), v.encode())
        if d.mpv_initialize(self.h) < 0:
            raise RuntimeError("mpv_initialize failed")

    def get(self, name):
        v = self.d.mpv_get_property_string(self.h, name.encode())
        return v.decode() if v is not None else None

    def load(self, url):
        self.d.mpv_command(self.h, (c_char_p * 4)(b"loadfile", url.encode(), b"replace", None))

    def end_reasons(self):
        while True:
            e = self.d.mpv_wait_event(self.h, 0).contents
            if e.event_id == EV_NONE:
                return
            if e.event_id == EV_END_FILE and e.data:
                yield END_REASONS.get(ctypes.cast(e.data, POINTER(EndFile)).contents.reason, "?")

    def close(self):
        self.d.mpv_terminate_destroy(self.h)


def play_alone(dll, url, seconds, untimed):
    """libmpv alone; returns (how it ended or None, last time-pos, whether the end was reached)."""
    opts = {"vo": "null", "ao": "null", "terminal": "no", "config": "no", "load-scripts": "no", "idle": "yes",
            "keep-open": "yes", "network-timeout": "10"}
    if untimed:
        opts["ao-null-untimed"] = "yes"
    m = Mpv(dll, opts)
    began, pos, at_end = time.time(), 0.0, False
    try:
        m.load(url)
        while time.time() - began < seconds and not at_end:
            time.sleep(0.25)
            list(m.end_reasons())
            if (p := m.get("time-pos")) is not None:
                pos = float(p)
            at_end = m.get("eof-reached") == "yes"
    finally:
        m.close()
    return pos, at_end


def ps(script, *args):
    out = subprocess.run(["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", script, *args],
                         capture_output=True, text=True, timeout=120)
    return out.stdout.strip().splitlines()


def moonbow_case(app, srv, path="/radio", wanted=3, verb="openlive", queue_next=None, quiet_for=0):
    """An invisible Moonbow on `path`, started with `verb` ("openlive": a station as the Radio pages start one; "open":
    anything else). True when the server saw `wanted` connections and Moonbow ends up playing, the station still the
    current item when `queue_next` (a file queued after it) is given. With `quiet_for` (seconds) the case is the
    opposite: Moonbow must NOT connect again, `wanted` is the number of connections that is all it may make."""
    port = srv.port
    exe = os.path.abspath(app)
    data = os.path.join(tempfile.gettempdir(), "mb-streamdrop-data")
    lib = os.path.join(tempfile.gettempdir(), "mb-streamdrop-lib")
    os.makedirs(lib, exist_ok=True)
    pid = int(ps(os.path.join(HERE, "launch.ps1"), "-Exe", exe, "-DataDir", data, "-Fresh", "-Library", lib)[-1])
    cmd = os.path.join(HERE, "command.ps1")

    def command(text, timeout=20000):
        return ps(cmd, "-ProcessId", str(pid), "-Command", text, "-TimeoutMs", str(timeout))

    try:
        for _ in range(60):
            if any(line.startswith("ok") for line in command("state", 5000)[:1]):
                break
            time.sleep(0.5)
        command("wait-idle", 40000)
        command(f"{verb} http://127.0.0.1:{port}{path}")
        if queue_next:
            command(f"queue {queue_next}")
        began, trail, ok = time.time(), [], False
        while time.time() - began < (quiet_for if quiet_for else 70):
            time.sleep(1.0)
            state = "\n".join(command("state", 8000))
            playing = "file=1" in state and "paused=0" in state
            pos = None  # empty while no file is loaded (between an end and the next open)
            for line in command("prop time-pos", 8000):
                if line.startswith("time-pos=") and line[9:]:
                    pos = float(line[9:])
            trail.append((round(time.time() - began), srv.counts.get(path, 0), playing, pos))
            if quiet_for:
                continue
            # all the connections the case needs; playing, with the position moving (and still on the station)
            if srv.counts.get(path, 0) >= wanted and playing and len(trail) > 3 and pos is not None and trail[-3][3] is not None \
                    and pos > trail[-3][3] + 1 and (not queue_next or "current=0" in state):
                ok = True
                break
        if quiet_for:
            ok = srv.counts.get(path, 0) == wanted
        for t, conns, playing, pos in trail[::4]:
            print(f"  t={t:>2} s  connections={conns}  playing={playing}  time-pos={pos}")
        return ok
    finally:
        subprocess.run(["powershell", "-NoProfile", "-Command", f"Stop-Process -Id {pid} -Force -ErrorAction SilentlyContinue"])


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--ffmpeg", default=r"C:\ProgramData\chocolatey\bin\ffmpeg.exe")
    ap.add_argument("--dll", default=os.path.join(ROOT, "third_party", "mpv", "libmpv-2.dll"))
    ap.add_argument("--app", help="Moonbow.exe: also check that it reconnects a cut radio stream")
    args = ap.parse_args()

    ok = True
    with tempfile.TemporaryDirectory(prefix="mb-streamdrop-") as tmp:
        mp3 = os.path.join(tmp, "tone.mp3")
        subprocess.run([args.ffmpeg, "-y", "-loglevel", "error", "-f", "lavfi", "-i",
                        f"sine=frequency=440:duration={TONE_SECONDS}", "-c:a", "libmp3lame", "-b:a", "48k", mp3], check=True)
        data = open(mp3, "rb").read()
        srv = Server(data)
        base = f"http://127.0.0.1:{srv.port}"
        print("libmpv alone (a connection cut once):")
        print(f"  {'stream':<28}{'result':<44}connections")
        for path, label, untimed in (("/radio", "radio, closed cleanly", False), ("/reset", "radio, connection reset", False),
                                     ("/file", "file with a length, reset", True)):
            srv.counts.clear()
            pos, at_end = play_alone(args.dll, base + path, 22, untimed)
            if path == "/file":
                carried = at_end and pos > TONE_SECONDS - 1
                ok = ok and carried
                what = f"played to its end ({pos:.1f} s)" if carried else f"STOPPED at {pos:.1f} s of {TONE_SECONDS}"
            else:
                what = f"carried on to {pos:.1f} s" if not at_end else f"ended at {pos:.1f} s"
            print(f"  {label:<28}{what:<44}{srv.counts.get(path, 0)}")
        if args.app:
            cases: list[tuple[str, dict, dict]] = [
                ("a station, first two connections cut", {"cuts": 2}, {"wanted": 3}),
                ("a station, cut, then refused twice (503) before it serves again", {"cuts": 1},
                 {"path": "/late", "wanted": 4}),
                ("a station with a file queued after it: the station is opened again, not skipped", {"cuts": 1},
                 {"wanted": 2, "queue_next": mp3}),
                ("not a station (opened with plain open): left alone, a film must not start over", {"cuts": 1},
                 {"verb": "open", "wanted": 1, "quiet_for": int(CUT_AFTER) + 14}),
            ]
            for label, server_args, case_args in cases:
                print(f"Moonbow, {label}:")
                good = moonbow_case(args.app, Server(data, **server_args), **case_args)
                print("  " + ("PASS" if good else "FAIL"))
                ok = ok and good
    print("PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
