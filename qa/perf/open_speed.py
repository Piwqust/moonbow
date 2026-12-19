"""Alternate Windows release builds, with a private trace and profile. Requires psutil and pywin32."""
import argparse
import ctypes as ct
import json
import os
from pathlib import Path
import statistics
import tempfile
import time

import psutil
import win32gui
import win32process


class Probe:
    def __init__(self, exe, folder, clip, options=None, more=()):
        self.folder = folder
        folder.mkdir(exist_ok=True)
        self.trace = folder / 'moonbow-trace.txt'
        self.trace.write_bytes(b'')
        (folder / 'ui.json').write_text('{"onboarded":"1","hint.shortcuts":"1"}')
        settings = {**(options or {}), 'audio.startupVolumeMode': 'fixed', 'audio.startupVolume': 0,
                    'playback.folderAsPlaylist': False,
                    'privacy.saveHistory': False, 'privacy.rememberPosition': False}
        (folder / 'settings.json').write_text(json.dumps({'version': 1, 'values': settings}))
        env = dict(os.environ, TEMP=str(folder), TMP=str(folder), MOONBOW_TRACE='1')
        self.proc = psutil.Popen([str(exe), '--automation', '--new-instance', '--data-dir', str(folder), str(clip),
                                  *map(str, more)], env=env)
        self.hwnd = None

    def find(self, hwnd, _):
        if (win32process.GetWindowThreadProcessId(hwnd)[1] == self.proc.pid
                and win32gui.GetClassName(hwnd) == 'MoonbowHost' and not win32gui.GetWindow(hwnd, 4)):
            self.hwnd = hwnd

    def command(self, command):
        if not self.hwnd:
            win32gui.EnumWindows(self.find, None)
        if not self.hwnd or win32process.GetWindowThreadProcessId(self.hwnd)[1] != self.proc.pid:
            raise RuntimeError('No automation window')
        data = ct.create_unicode_buffer(command)
        # COPYDATASTRUCT, as in tools/dev/command.ps1. The middle field is DWORD plus alignment padding.
        packet = (ct.c_size_t * 3)(0x4C554D, ct.sizeof(data), ct.addressof(data))
        result = ct.c_size_t()
        sent = ct.windll.user32.SendMessageTimeoutW(ct.c_void_p(self.hwnd), 74, 0, ct.byref(packet), 2, 5000,
                                                    ct.byref(result))
        if not sent or not result.value:
            raise RuntimeError(f'Command failed: {command}')
        reply = self.folder / f'moonbow-cmd-{self.proc.pid}.txt'
        return reply.read_text(encoding='utf-8').partition('\n')[2].strip()

    def wait_playing(self, count):
        deadline = time.monotonic() + 15
        while time.monotonic() < deadline and self.proc.poll() is None:
            if not self.hwnd:
                win32gui.EnumWindows(self.find, None)
            if self.hwnd:
                state = self.command('state').splitlines()
                if 'file=1' in state and f'queue={count}' in state:
                    position = self.command('prop time-pos').partition('=')[2]
                    if position and float(position) > 0:
                        return
            time.sleep(.05)
        raise RuntimeError(f'No playback with {count} queue entries in {self.folder.name}')

    def close(self):
        if self.proc.poll() is None:
            try:
                self.command('action app.quit')
                self.proc.wait(5)
            finally:
                if self.proc.poll() is None:
                    self.proc.kill()
                    self.proc.wait()

    def steady(self, seconds):
        # Exclude first-frame costs, then sample without polling during the interval.
        time.sleep(2.5)

        def counters():
            return {key: float(self.command('prop ' + key).partition('=')[2])
                    for key in ('time-pos', 'frame-drop-count', 'decoder-frame-drop-count')}

        before = counters()
        cpu = self.proc.cpu_times()
        start = time.perf_counter()
        time.sleep(seconds)
        elapsed = time.perf_counter() - start
        end = self.proc.cpu_times()
        after = counters()
        if after['time-pos'] - before['time-pos'] < elapsed * .9:
            raise RuntimeError('Playback stalled or ended. Use a longer clip.')
        usage = (end.user - cpu.user + end.system - cpu.system) / elapsed
        return {'CPU % of one core': round(100 * usage, 2),
                'private MiB': round(self.proc.memory_info().private / 2**20, 1),
                'output drops': after['frame-drop-count'] - before['frame-drop-count'],
                'decoder drops': after['decoder-frame-drop-count'] - before['decoder-frame-drop-count']}


def measure(exe, folder, clip, playlist, count, seconds):
    p = Probe(exe, folder, clip)
    timings = {}
    try:
        time.sleep(.75)
        p.wait_playing(1)
        decoder = p.command('prop hwdec-current').partition('=')[2]
        steady = p.steady(seconds) if seconds else {}
        if playlist:
            created = p.proc.create_time()
            for name, path in [('playlist', playlist), ('switch', clip)]:
                # Same wall clock as Trace.h, measured from Windows process creation.
                at = (time.time_ns() / 1e9 - created) * 1000
                tick = time.perf_counter()
                p.command(f'open {path}')
                timings[name] = (at, (time.perf_counter() - tick) * 1000)
                time.sleep(.35)
                p.wait_playing(count if name == 'playlist' else 1)
    finally:
        p.close()

    # The tracing CRT stream opens exclusively. Even briefly polling the file during
    # playback can suppress the very milestone being timed on a busy machine.
    lines = p.trace.read_text(errors='replace').splitlines()

    def milestone(label, nth=1):
        hits = [line for line in lines if line.endswith(' ' + label)]
        if len(hits) < nth:
            raise RuntimeError(f'Missing {label} #{nth} in {exe} for {clip}')
        return float(hits[nth - 1].split()[0])

    row = {label: milestone(label) for label in ('first frame', 'mpv ready', 'file loaded', 'playback started')}
    row['decoder'] = decoder
    row.update(steady)
    for i, (name, (at, elapsed)) in enumerate(timings.items(), 2):
        row[name + ' UI'] = round(elapsed, 2)
        row[name + ' playback'] = round(milestone('playback started', i) - at, 1)
    return row


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('clips', nargs='+', type=Path)
    parser.add_argument('--exe', type=Path, default=Path(__file__).resolve().parents[2] / 'build/Moonbow.exe')
    parser.add_argument('--before', type=Path)
    parser.add_argument('--runs', type=int, default=5)
    parser.add_argument('--playlist', type=int, default=0, help='also open a local M3U of this size and switch back')
    parser.add_argument('--steady', type=int, default=0, help='seconds to sample CPU, memory and dropped frames')
    parser.add_argument('--json', type=Path)
    args = parser.parse_args()
    if args.runs < 1 or args.playlist < 0 or args.steady < 0:
        parser.error('Use at least one run and non-negative playlist size and duration')
    builds = {'after': args.exe.resolve(strict=True)}
    if args.before:
        builds['before'] = args.before.resolve(strict=True)
    rows = []
    with tempfile.TemporaryDirectory(prefix='moonbow-speed-') as tmp:
        root = Path(tmp)
        clips = [p.resolve(strict=True) for p in args.clips]
        playlist = root / 'large.m3u8' if args.playlist else None
        if playlist:
            playlist.write_text('#EXTM3U\n' + ''.join(f'#EXTINF:18,Item {i}\n{clips[0]}\n' for i in range(args.playlist)),
                                encoding='utf-8')
        # Warm each build once per clip. Alternate first/second within each pair.
        for run in range(args.runs + 1):
            for clip in clips:
                for name in list(builds)[::1 if run % 2 else -1]:
                    result = measure(builds[name], root / name, clip, playlist if clip == clips[0] else None,
                                     args.playlist, args.steady if run else 0)
                    if run:
                        rows.append(dict(build=name, file=str(clip), run=run, **result))
                        print(run, name, clip.name, result, flush=True)
            if args.json and rows:
                args.json.write_text(json.dumps(rows, indent=2), encoding='utf-8')
    for clip in clips:
        for name in builds:
            samples = [r for r in rows if r['file'] == str(clip) and r['build'] == name]
            print('median (timings in ms)', name, clip.name,
                  {k: round(statistics.median(r[k] for r in samples), 2) for k in samples[0] if isinstance(samples[0][k], float)})


if __name__ == '__main__':
    main()
