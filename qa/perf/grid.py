"""Open files as a grid in an isolated player: how soon every picture is up, what it costs, how much stays after.

The player's window stays hidden (--automation). Needs psutil and pywin32.
"""
import argparse
import json
from pathlib import Path
import re
import tempfile
import time

from open_speed import Probe


def cells(p):
    """[(current, ready, failed, drops)] of every picture."""
    return [(bool(m[1]), m[2] == '1', m[3] == '1', int(m[4])) for m in
            re.finditer(r'^\d+(\*?) ready=(\d) failed=(\d) .*?drops=(-?\d+)', p.command('grid'), re.M)]


def cost(p, seconds):
    cpu, t = p.proc.cpu_times(), time.perf_counter()
    time.sleep(seconds)
    end, took = p.proc.cpu_times(), time.perf_counter() - t
    return round(100 * (end.user - cpu.user + end.system - cpu.system) / took)


def run(exe, folder, files, settings, seconds, hook):
    p = Probe(exe, folder, files[0], settings, files[1:])
    try:
        time.sleep(1)
        p.wait_playing(len(files))
        time.sleep(1)
        alone = p.proc.memory_info().private / 2**20
        t = time.perf_counter()
        p.command('action video.grid')
        up = None
        while time.perf_counter() - t < 20:
            c = cells(p)
            if c and all(ready or failed for _, ready, failed, _ in c):
                up = time.perf_counter() - t
                break
            time.sleep(.03)
        time.sleep(2.5)
        before = sum(c[3] for c in cells(p) if c[3] > 0)
        row = {'cells': len(cells(p)), 'up s': up and round(up, 2), 'cpu %': cost(p, seconds)}
        if hook:
            hook(p)
        after = sum(c[3] for c in cells(p) if c[3] > 0)
        row.update({'dropped': after - before, 'private MB': round(p.proc.memory_info().private / 2**20),
                    'threads': p.proc.num_threads()})
        p.command('action video.grid')
        time.sleep(2.5)
        row['MB before, after'] = (round(alone), round(p.proc.memory_info().private / 2**20))
        return row
    finally:
        p.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('files', nargs='+', type=Path)
    parser.add_argument('--exe', type=Path, default=Path(__file__).resolve().parents[2] / 'build/Moonbow.exe')
    parser.add_argument('--before', type=Path, help='another build to compare with')
    parser.add_argument('--runs', type=int, default=1)
    parser.add_argument('--seconds', type=float, default=4)
    parser.add_argument('--set', default='{}', help='settings, JSON')
    args = parser.parse_args()
    files = [f.resolve(strict=True) for f in args.files]
    with tempfile.TemporaryDirectory(prefix='moonbow-grid-', ignore_cleanup_errors=True) as tmp:
        for i in range(args.runs):
            for name, exe in (('before', args.before), ('now', args.exe)):
                if exe:
                    print(f'{name:6}', run(exe.resolve(strict=True), Path(tmp) / f'{i}{name}', files, json.loads(args.set),
                                           args.seconds, None), flush=True)


if __name__ == '__main__':
    main()
