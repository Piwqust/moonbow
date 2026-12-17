"""Exercise the real seek bar of an isolated Windows player. Use local CFR videos of at least 15 seconds."""
import argparse
import ctypes
import json
from pathlib import Path
import re
from statistics import median
import tempfile
import time

import win32gui

from open_speed import Probe


# Alternate long and short jumps. Leave a margin for the bar's padding.
POINTS = [.764, .184, .917, .444, .840, .231, .655, .671, .440, .121, .330, .932, .516, .230, .812, .454]


def geometry(p):
    p.command('dump')
    tree = (p.folder / f'moonbow-tree-{p.proc.pid}.txt').read_text(encoding='utf-8')
    scale = float(re.search(r'scale=([0-9.]+)', tree)[1])
    for box in re.findall(r'app::SeekBar \[(\d+),(\d+) (\d+)x(\d+)\]', tree):
        x, y, w, h = map(int, box)
        if w > 100 and h > 0:
            return lambda f: (round((y + h / 2) * scale) << 16) | round((x + w * f) * scale)
    raise RuntimeError('No visible seek bar')


def click(p, at, shift=False):
    # WM_APP + 45 is the test-only modifier override. Do not touch the user's pointer or keyboard.
    if shift:
        win32gui.PostMessage(p.hwnd, 0x8000 + 45, 2, 0)
    for msg, buttons in [(0x200, 0), (0x201, 1), (0x202, 0)]:
        win32gui.PostMessage(p.hwnd, msg, buttons, at)
    if shift:
        win32gui.PostMessage(p.hwnd, 0x8000 + 45, 0, 0)


def events(path):
    # Both clocks are mpv's. A two-stage seek has two restarts at the same requested target.
    rows = []
    pause_at = None
    for line in path.read_text(encoding='utf-8', errors='replace').splitlines():
        if '[cplayer]' not in line:
            continue
        if 'Run command: set,' in line and 'name="pause", value="yes"' in line:
            pause_at = float(line[1:line.index(']')])
        hit = re.search(r'Run command: seek, .*target="([0-9.]+)", flags="absolute\+(\w+)"', line)
        if hit:
            target = float(hit[1])
            if not rows or rows[-1]['target'] != target:
                rows.append(dict(target=target, at=pause_at or float(line[1:line.index(']')]), modes=[]))
            pause_at = None
            rows[-1]['modes'].append(hit[2])
        if rows and 'playback restart complete @' in line:
            row = rows[-1]
            ms = round(1000 * (float(line[1:line.index(']')]) - row['at']))
            row.setdefault('first_ms', ms)
            if row['modes'][-1] == 'keyframes':
                row['preview_paused'] = '(paused)' in line
            row['last_ms'] = ms
            row['landed'] = float(line.split('complete @ ')[1].split(',')[0])
    return rows


def run(exe, folder, clip, mode, interval, preview):
    log = folder / 'seek.log'
    options = {'general.extraOptions': f'--log-file="{log.as_posix()}"', 'video.quality': 'high',
               'playback.seekPreview': preview, 'playback.seekPrecise': mode != 'fast'}
    p = Probe(exe, folder, clip, options)
    try:
        time.sleep(1)
        p.wait_playing(1)
        fps = float(p.command('prop container-fps').partition('=')[2])
        if mode != 'playing':
            p.command('action playback.play_pause')
            time.sleep(.15)
            if 'paused=1' not in p.command('state'):
                raise RuntimeError('Not paused')
        at = geometry(p)
        for f in POINTS:
            click(p, at(f), shift=mode == 'shift')
            time.sleep(interval)
        time.sleep(.25)
    finally:
        p.close()
    rows = events(log)
    if len(rows) != len(POINTS) or any('last_ms' not in row for row in rows):
        raise RuntimeError(f'{clip.name} {mode}: incomplete seeks. Increase --interval or check the log format.')
    quick = mode in ('fast', 'shift')
    for r in rows:
        if r['modes'][-1] != ('keyframes' if quick else 'exact'):
            raise RuntimeError(f'Wrong seek mode: {r}')
        if not quick and 'keyframes' in r['modes'] and not r.get('preview_paused'):
            raise RuntimeError(f'Audio not held during preview: {r}')
        r['error_s'] = round(abs(r['target'] - r['landed']), 4)
        if not quick and r['error_s'] > 1 / fps + .002:
            raise RuntimeError(f'Off by more than one frame: {r}')
    print(clip.name, mode, 'first ms', median(r['first_ms'] for r in rows),
          'settled ms', median(r['last_ms'] for r in rows), 'max error s', max(r['error_s'] for r in rows), flush=True)
    return rows


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('clips', nargs='+', type=Path)
    parser.add_argument('--exe', type=Path, default=Path(__file__).resolve().parents[2] / 'build/Moonbow.exe')
    parser.add_argument('--json', type=Path)
    parser.add_argument('--interval', type=float, default=.8)
    parser.add_argument('--modes', default='paused,playing,fast,shift')
    parser.add_argument('--preview', action='store_true')
    args = parser.parse_args()
    ctypes.windll.user32.SetThreadDpiAwarenessContext(ctypes.c_void_p(-4))
    results = []
    with tempfile.TemporaryDirectory(prefix='moonbow-seek-') as tmp:
        for clip in args.clips:
            for mode in args.modes.split(','):
                if mode not in ('paused', 'playing', 'fast', 'shift'):
                    parser.error('Unknown mode ' + mode)
                rows = run(args.exe.resolve(strict=True), Path(tmp) / str(len(results)), clip.resolve(strict=True),
                           mode, args.interval, args.preview)
                results.append(dict(clip=clip.name, mode=mode, rows=rows))
                if args.json:
                    args.json.write_text(json.dumps(results, indent=2), encoding='utf-8')


if __name__ == '__main__':
    main()
