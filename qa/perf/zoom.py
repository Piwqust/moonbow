"""Turn the wheel over an isolated player with Ctrl held, drag the zoomed picture, resize the window: what does one see?

Windows messages only, as in scrub.py: the user's pointer, keyboard and focus are not touched. Needs psutil and pywin32.
`fps` counts mpv's own flips, `pictures` the different zooms and positions it was given, `jump` the largest change of
size from one to the next, `worst gap` is the longest time without a flip. `shaders` are the ones built from source: the
cache is empty at the start.
"""
import argparse
import ctypes
import json
from pathlib import Path
import re
import tempfile
import time

import win32gui

from open_speed import Probe

# Every option that makes a frame dear is on.
HEAVY = {'video.quality': 'high', 'video.smoothMotion': True, 'video.superResolution': True}
MODS, MOVE, DOWN, UP, WHEEL = 0x802D, 0x200, 0x201, 0x202, 0x20A  # MODS: Host::kAutomationModsMessage


def pack(x, y):
    return (int(y) & 0xFFFF) << 16 | (int(x) & 0xFFFF)


def number(p, name):
    value = p.command('prop ' + name).partition('=')[2]
    return float(value) if value else 0.0


def tail(path, at):
    with open(path, 'rb') as f:
        f.seek(at)
        return f.read().decode('utf-8', 'replace').partition('\n')[2]  # mpv writes in blocks: the first line is cut


def measure(p, log, stats, act, seconds):
    """`act` runs with the counters and the logs of the same stretch of time around it."""
    dropped, size, at = number(p, 'frame-drop-count'), log.stat().st_size, stats.stat().st_size
    cpu, t = p.proc.cpu_times(), time.perf_counter()
    stall = act() or 0
    while time.perf_counter() - t < seconds:
        time.sleep(.01)
    took = time.perf_counter() - t
    end = p.proc.cpu_times()
    text = tail(log, size)
    flips = [int(line.split()[0]) / 1e9 for line in tail(stats, at).splitlines() if "start video-flip" in line]
    boxes = re.findall(r'Video display: (\(.*?\) (\d+)x.*)', text)
    widths = [int(w) for _, w in boxes]
    built = [float(m) for m in re.findall(r'Spent ([0-9.]+) ms translating (?:GLSL|HLSL)', text)]
    gaps = [b - a for a, b in zip(flips, flips[1:])] or [0]
    return {'fps': round(len(flips) / took), 'pictures': len(dict.fromkeys(boxes)),
            'jump %': round(100 * max([max(a, b) / min(a, b) - 1 for a, b in zip(widths, widths[1:])] or [0]), 1),
            'worst gap ms': round(1000 * max(gaps)), 'dropped': int(number(p, 'frame-drop-count') - dropped),
            'shaders': len(built) // 2, 'building ms': round(sum(built)), 'ui stall ms': round(stall),
            'cpu %': round(100 * (end.user - cpu.user + end.system - cpu.system) / took)}, text


def run(exe, folder, clip, options, args):
    log, stats = folder / 'zoom.log', folder / 'zoom.stats'
    cache = folder / 'shaders'
    cache.mkdir(parents=True)
    p = Probe(exe, folder, clip, {**options, 'general.extraOptions':
                                  f'--log-file="{log.as_posix()}" --msg-level=all=v,vo=debug --dump-stats="{stats.as_posix()}" '
                                  f'--gpu-shader-cache-dir="{cache.as_posix()}" {args.mpv}'})
    rows = {}
    try:
        time.sleep(1)
        p.wait_playing(1)
        time.sleep(2)
        w, h = win32gui.GetClientRect(p.hwnd)[2:]
        x, y = w * 2 // 3, h // 3
        sx, sy = win32gui.ClientToScreen(p.hwnd, (x, y))

        def answer():
            t = time.perf_counter()
            p.command('seek-state')
            return 1000 * (time.perf_counter() - t)

        def wheel(steps, notch, gap=.04):
            win32gui.PostMessage(p.hwnd, MODS, 1, 0)
            worst = 0
            for _ in range(steps):
                win32gui.PostMessage(p.hwnd, WHEEL, ((120 * notch) & 0xFFFF) << 16 | 8, pack(sx, sy))
                worst = max(worst, answer())
                time.sleep(gap)
            win32gui.PostMessage(p.hwnd, MODS, 0, 0)
            return worst

        def drag():
            win32gui.PostMessage(p.hwnd, DOWN, 1, pack(x, y))
            worst = 0
            for i in range(180):
                k = i if i < 90 else 180 - i
                win32gui.PostMessage(p.hwnd, MOVE, 1, pack(x - 3 * k, y + 2 * k))
                if i % 10 == 0:
                    worst = max(worst, answer())
                time.sleep(.008)
            win32gui.PostMessage(p.hwnd, UP, 0, pack(x, y))
            return worst

        def resize():
            left, top, right, bottom = win32gui.GetWindowRect(p.hwnd)
            win32gui.SendMessage(p.hwnd, 0x231, 0, 0)  # WM_ENTERSIZEMOVE, as a hand on the border does
            for i in range(90):
                k = 4 * min(i, 90 - i)
                win32gui.SetWindowPos(p.hwnd, 0, 0, 0, right - left - 2 * k, bottom - top - k, 0x16)  # no move, order, activation
                time.sleep(.012)
            win32gui.SetWindowPos(p.hwnd, 0, 0, 0, right - left, bottom - top, 0x16)
            win32gui.SendMessage(p.hwnd, 0x232, 0, 0)

        win32gui.PostMessage(p.hwnd, MOVE, 0, pack(x, y))
        texts = []
        for name, act in (('still', lambda: None), ('wheel in', lambda: wheel(12, 1)), ('drag', drag),
                          ('wheel out', lambda: wheel(12, -1)), ('in again', lambda: wheel(12, 1)), ('out again', lambda: wheel(12, -1)),
                          ('window', resize)):
            if args.only and name not in args.only.split(','):
                continue
            rows[name], text = measure(p, log, stats, act, 2.2)
            rows[name]['zoom'] = round(number(p, 'video-zoom'), 2)
            texts.append(f'===== {name}\n{text}')
            print(f'{clip.stem:10} {name:9}', rows[name], flush=True)
        if args.logs:
            (args.logs / f'{clip.stem}-zoom.log').write_text('\n'.join(texts), encoding='utf-8')
            (args.logs / f'{clip.stem}-zoom.stats').write_bytes(stats.read_bytes())
            (args.logs / f'{clip.stem}-trace.txt').write_bytes(p.trace.read_bytes())
    finally:
        p.close()
    return rows


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('clips', nargs='+', type=Path)
    parser.add_argument('--exe', type=Path, default=Path(__file__).resolve().parents[2] / 'build/Moonbow.exe')
    parser.add_argument('--light', action='store_true', help='the default settings instead of the dearest ones')
    parser.add_argument('--set', default='{}', help='settings on top of those, JSON')
    parser.add_argument('--mpv', default='', help='more options for mpv')
    parser.add_argument('--only', default='', help='passes, comma separated')
    parser.add_argument('--json', type=Path)
    parser.add_argument('--logs', type=Path, help="keep mpv's logs here")
    args = parser.parse_args()
    ctypes.windll.user32.SetThreadDpiAwarenessContext(ctypes.c_void_p(-4))
    ctypes.windll.winmm.timeBeginPeriod(1)
    if args.logs:
        args.logs.mkdir(parents=True, exist_ok=True)
    results = {}
    with tempfile.TemporaryDirectory(prefix='moonbow-zoom-', ignore_cleanup_errors=True) as tmp:
        for i, clip in enumerate(args.clips):
            results[clip.name] = run(args.exe.resolve(strict=True), Path(tmp) / str(i), clip.resolve(strict=True),
                                     {**({} if args.light else HEAVY), **json.loads(args.set)}, args)
    if args.json:
        args.json.write_text(json.dumps(results, indent=2), encoding='utf-8')


if __name__ == '__main__':
    main()
