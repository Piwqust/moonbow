"""Drag the real seek bar of an isolated Windows player and report what the picture does meanwhile.

Windows messages only: the user's pointer, keyboard and focus are not touched. Needs psutil and pywin32.
"""
import argparse
import bisect
import ctypes
import json
from pathlib import Path
import re
from statistics import mean, median
import tempfile
import time

import win32gui

from open_speed import Probe
from timeline import geometry

HZ = 125  # an ordinary mouse
DOWN, MOVE, UP = 0x201, 0x200, 0x202


def ease(a, b, seconds):
    n = max(1, round(seconds * HZ))
    return [a + (b - a) * (i + 1) / n for i in range(n)]


def hold(a, seconds):
    return [a] * round(seconds * HZ)


# Fractions of the bar, one per mouse report. Every path ends where the button is released.
PATHS = {
    'click': [.62],
    'slow': [.30] + ease(.30, .40, 3),                 # looking for a moment
    'back': [.60] + ease(.60, .50, 3),                 # the same, backwards
    'sweep': [.10] + ease(.10, .85, 1.5),              # across the whole film
    'hunt': [.20] + ease(.20, .55, .5) + hold(.55, .35) + ease(.55, .51, 1) + hold(.51, .3) + ease(.51, .53, 1),
}


def drag(p, at, path):
    """Returns [(seconds since the press, fraction)]."""
    track = []
    start = time.perf_counter()
    win32gui.PostMessage(p.hwnd, MOVE, 0, at(path[0]))
    for i, f in enumerate(path):
        while time.perf_counter() - start < i / HZ:
            pass
        win32gui.PostMessage(p.hwnd, MOVE if i else DOWN, 1, at(f))
        track.append((time.perf_counter() - start, f))
    win32gui.PostMessage(p.hwnd, UP, 0, at(path[-1]))
    return track, time.perf_counter() - start


def parse(text):
    """mpv's own log: what was asked for and what came up, in its clock."""
    seeks, shown, frame_at = [], [], None
    for line in text.splitlines():
        if '[cplayer]' not in line:
            continue
        t = float(line[1:line.index(']')])
        hit = re.search(r'Run command: seek, .*target="(-?[0-9.]+)", flags="absolute\+(\w+)"', line)
        if hit:
            seeks.append((t, float(hit[1]), hit[2]))
        elif 'first video frame after restart shown' in line:
            frame_at = t
        elif 'playback restart complete @' in line:
            shown.append(dict(t=frame_at or t, pts=float(line.split('complete @ ')[1].split(',')[0]),
                              paused='(paused)' in line, how=seeks[-1][2] if seeks else ''))
            frame_at = None
    return seeks, shown


def report(track, released, seeks, shown, duration, fps, one_way):
    t0 = seeks[0][0]
    times = [t for t, _ in track]
    # A fraction of the widget, not of the track inside it: the seeks say what each one meant in seconds.
    final = seeks[-1][1]
    first = seeks[0][1]
    a, b = track[0][1], track[-1][1]
    scale = (final - first) / (b - a) if abs(b - a) > 1e-6 else duration

    def target(t):
        i = max(0, bisect.bisect_right(times, t) - 1)
        return first + (track[i][1] - a) * scale

    frames = [dict(s, t=s['t'] - t0) for s in shown if s['t'] >= t0]
    live = [f for f in frames if f['t'] <= released]
    tail = [f for f in frames if f['t'] > released]
    right = [f for f in frames if abs(f['pts'] - final) <= 1 / fps + .006]
    if not right:
        raise RuntimeError(f'Never landed on {final}: {frames[-3:]}')
    landed = next(f for f in frames if f in right and all(g in right for g in frames[frames.index(f):]))
    gaps = [y['t'] - x['t'] for x, y in zip([dict(t=0)] + live, live + [dict(t=released)])]
    out = dict(seeks=len(seeks), frames=len(frames), other=sum(f not in right for f in tail),
               settle_ms=max(0, round(1000 * (landed['t'] - (released if released > .1 else 0)))),
               sound=sum(not f['paused'] for f in live) if released > .1 else 0)
    if released > .1:
        errors = [abs(f['pts'] - target(f['t'])) for f in live] or [duration]
        steps = [y['pts'] - x['pts'] for x, y in zip(live, live[1:])]
        out.update(new_fps=round((1 + sum(abs(s) > .5 / fps for s in steps)) / released, 1),
                   gap_ms=round(1000 * median(gaps)), worst_gap_ms=round(1000 * max(gaps)),
                   off_s=round(mean(errors), 2), worst_off_s=round(max(errors), 2))
        if one_way:  # times the picture went against the hand
            out['against'] = sum(s * (b - a) < -.5 / fps for s in steps)
    elif len(frames) > 1:
        out['other'] = sum(f not in right for f in frames)
    return out


def run(exe, folder, clip, names, preview, log_to):
    log = folder / 'scrub.log'
    p = Probe(exe, folder, clip, {'general.extraOptions': f'--log-file="{log.as_posix()}"', 'video.quality': 'high',
                                  'playback.seekPreview': preview})
    rows = {}
    try:
        time.sleep(1)
        p.wait_playing(1)
        fps = float(p.command('prop container-fps').partition('=')[2])
        duration = float(p.command('prop duration').partition('=')[2])
        at = geometry(p)
        for name in names:
            size = log.stat().st_size
            track, released = drag(p, at, PATHS[name])
            time.sleep(1.6)
            with open(log, 'rb') as f:
                f.seek(size)
                text = f.read().decode('utf-8', 'replace')
            if log_to:
                (log_to / f'{clip.stem}-{name}.log').write_text(text, encoding='utf-8')
            rows[name] = report(track, released, *parse(text), duration, fps, name != 'hunt')
            print(f'{clip.stem:28} {name:6}', rows[name], flush=True)
    finally:
        p.close()
    return rows


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('clips', nargs='+', type=Path)
    parser.add_argument('--exe', type=Path, default=Path(__file__).resolve().parents[2] / 'build/Moonbow.exe')
    parser.add_argument('--paths', default=','.join(PATHS))
    parser.add_argument('--no-preview', action='store_true')
    parser.add_argument('--json', type=Path)
    parser.add_argument('--logs', type=Path, help='keep the mpv log of every drag here')
    args = parser.parse_args()
    ctypes.windll.user32.SetThreadDpiAwarenessContext(ctypes.c_void_p(-4))
    ctypes.windll.winmm.timeBeginPeriod(1)
    if args.logs:
        args.logs.mkdir(parents=True, exist_ok=True)
    results = {}
    with tempfile.TemporaryDirectory(prefix='moonbow-scrub-') as tmp:
        for i, clip in enumerate(args.clips):
            results[clip.name] = run(args.exe.resolve(strict=True), Path(tmp) / str(i), clip.resolve(strict=True),
                                     args.paths.split(','), not args.no_preview, args.logs)
    if args.json:
        args.json.write_text(json.dumps(results, indent=2), encoding='utf-8')


if __name__ == '__main__':
    main()
