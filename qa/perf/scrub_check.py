"""What may go wrong around a drag of the seek bar: playback left held, the wrong place, a skipped file.

Drives an invisible --automation instance, prints PASS or FAIL per case; exit code 1 when one fails.
    python -B qa/perf/scrub_check.py --music song.mp3 a.mkv b.mkv      (videos of at least a minute)
"""
import argparse
import ctypes
import functools
import http.server
from pathlib import Path
import re
import sys
import tempfile
import threading
import time

import win32gui

from open_speed import Probe
from timeline import geometry

DOWN, MOVE, UP, KEY = 0x201, 0x200, 0x202, 0x100
failed = []


class Ranges(http.server.SimpleHTTPRequestHandler):
    """A web server that answers Range, so that mpv can seek in the stream."""
    protocol_version = 'HTTP/1.1'

    def do_GET(self):
        path = Path(self.translate_path(self.path))
        size = path.stat().st_size
        hit = re.match(r'bytes=(\d+)-(\d*)', self.headers.get('Range', ''))
        start, end = (int(hit[1]), int(hit[2] or size - 1)) if hit else (0, size - 1)
        self.send_response(206 if hit else 200)
        self.send_header('Accept-Ranges', 'bytes')
        self.send_header('Content-Length', str(end - start + 1))
        if hit:
            self.send_header('Content-Range', f'bytes {start}-{end}/{size}')
        self.end_headers()
        with open(path, 'rb') as f:
            f.seek(start)
            left = end - start + 1
            try:
                while left > 0 and (data := f.read(min(1 << 18, left))):
                    self.wfile.write(data)
                    left -= len(data)
            except OSError:
                self.close_connection = True

    def log_message(self, *_):
        pass


class Bar:
    def __init__(self, p):
        self.p = p
        self.at = geometry(p)

    def post(self, msg, f, buttons=1):
        win32gui.PostMessage(self.p.hwnd, msg, buttons, self.at(f))

    def press(self, f):
        self.post(MOVE, f, 0)
        self.post(DOWN, f)

    def move(self, a, b, seconds=.4):
        n = max(1, round(seconds * 125))
        for i in range(n):
            self.post(MOVE, a + (b - a) * (i + 1) / n)
            time.sleep(.008)

    def drag(self, a, b, seconds=.4):
        self.press(a)
        self.move(a, b, seconds)

    def release(self, f):
        self.post(UP, f, 0)


def number(p, name):
    value = p.command('prop ' + name).partition('=')[2]
    return float(value) if value else -1


def held(p):
    return p.command('prop pause') == 'pause=yes'


def paused(p):
    return 'paused=1' in p.command('state').splitlines()


def target(p):
    return float(re.search(r'target=(-?[\d.]+)', p.command('seek-state'))[1])


def until(what, seconds=4):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        if what():
            return True
        time.sleep(.03)
    return False


def check(name, **facts):
    wrong = [k for k, ok in facts.items() if not ok]
    print('PASS ' if not wrong else 'FAIL ', name, '' if not wrong else wrong, flush=True)
    if wrong:
        failed.append(name)


def runs(p):
    """Plays by itself again: not held, the time moves, the bar shows mpv's own time."""
    if not until(lambda: target(p) < 0 and not held(p)):
        return False
    t = number(p, 'time-pos')
    return until(lambda: number(p, 'time-pos') > t + .1, 2) and not paused(p)


def video(p, second):
    b = Bar(p)
    length = number(p, 'duration')
    b.drag(.3, .5)
    time.sleep(.5)
    place = target(p)
    check('held while the button is down', held=held(p), shows_playing=not paused(p),
          near=abs(place - length * .5) < length * .05, frame=abs(number(p, 'time-pos') - place) < .1)
    b.release(.5)
    check('plays on after the release', runs=runs(p), place=0 <= number(p, 'time-pos') - place < 3)

    before = number(p, 'time-pos')
    b.drag(.5, .8)
    win32gui.PostMessage(p.hwnd, KEY, 0x1B, 0)
    check('Esc goes back', runs=runs(p), place=abs(number(p, 'time-pos') - before) < 4)
    b.release(.8)

    b.drag(.4, .6)
    win32gui.PostMessage(p.hwnd, KEY, 0x20, 0)
    time.sleep(.1)
    b.release(.6)
    until(lambda: target(p) < 0)
    time.sleep(.3)
    check('Space during a drag pauses after it', paused=paused(p), held=held(p))
    b.drag(.6, .2)
    b.release(.2)
    until(lambda: target(p) < 0)
    time.sleep(.3)
    check('a drag while paused stays paused', paused=paused(p), held=held(p),
          place=abs(number(p, 'time-pos') - length * .2) < length * .05)
    p.command('action playback.play_pause')

    for i in range(20):
        b.press(.2 + .03 * i)
        b.release(.2 + .03 * i)
        time.sleep(.02)
    check('twenty quick clicks', runs=runs(p), place=abs(number(p, 'time-pos') - length * .77) < length * .05)

    b.drag(.3, .6)
    p.command('set interface.barStyle minimal')
    time.sleep(.2)
    check('the bar is rebuilt under the pointer', runs=runs(p))
    b.release(.6)
    p.command('set interface.barStyle floating')
    p.command('wait-idle')
    time.sleep(.3)
    b = Bar(p)

    b.drag(.3, .6)
    p.command(f'open {second}')
    check('another file opens during a drag', runs=until(lambda: number(p, 'time-pos') > .3) and runs(p))
    b.release(.6)
    check('and its release is ignored', runs=runs(p), place=number(p, 'time-pos') < 8)

    length = number(p, 'duration')
    p.command(f'queue {second}')
    time.sleep(.5)
    b.drag(.5, 1.0)
    time.sleep(1)
    check('held at the very end: the next file waits', held=held(p), first='current=0' in p.command('state'))
    b.move(1.0, .4)
    b.release(.4)
    check('and back from the end', runs=runs(p), first='current=0' in p.command('state'))
    b.drag(.5, 1.0)
    b.release(1.0)
    check('let go at the end: the next file', next=until(lambda: 'current=1' in p.command('state')))

    until(lambda: number(p, 'time-pos') > .3)
    p.command('set playback.seekPrecise false')
    b.drag(.3, .7)
    b.release(.7)
    check('keyframes only (Seek precisely off)', runs=runs(p),
          place=abs(number(p, 'time-pos') - length * .7) < 13)


def simple(p, name):
    b = Bar(p)
    length = number(p, 'duration')
    b.drag(.2, .6)
    time.sleep(.3)
    silent = held(p)
    b.release(.6)
    check(name, held=silent, runs=runs(p), place=abs(number(p, 'time-pos') - length * .6) < length * .06)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('clips', nargs=2, type=Path)
    parser.add_argument('--music', type=Path)
    parser.add_argument('--exe', type=Path, default=Path(__file__).resolve().parents[2] / 'build/Moonbow.exe')
    args = parser.parse_args()
    ctypes.windll.user32.SetThreadDpiAwarenessContext(ctypes.c_void_p(-4))
    first, second = (c.resolve(strict=True) for c in args.clips)
    server = http.server.ThreadingHTTPServer(('127.0.0.1', 0), functools.partial(Ranges, directory=str(first.parent)))
    threading.Thread(target=server.serve_forever, daemon=True).start()
    cases = [(first, lambda p: video(p, second)),
             (f'http://127.0.0.1:{server.server_port}/{first.name}', lambda p: simple(p, 'a web stream'))]
    if args.music:
        cases.append((args.music.resolve(strict=True), lambda p: simple(p, 'a song')))
    with tempfile.TemporaryDirectory(prefix='moonbow-scrubcheck-') as tmp:
        for i, (clip, case) in enumerate(cases):
            p = Probe(args.exe.resolve(strict=True), Path(tmp) / str(i), clip, {'interface.autoHide': 'never'})
            try:
                time.sleep(1)
                p.wait_playing(1)
                case(p)
            finally:
                p.close()
    server.shutdown()
    print(len(failed), 'failed')
    sys.exit(bool(failed))


if __name__ == '__main__':
    main()
