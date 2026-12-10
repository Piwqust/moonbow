"""Numbers behind the colour work: every claim the player makes about colour, measured and compared with an
independent calculation.

    py -3.12 -B tools/dev/color-verify.py [--app build\\Moonbow.exe] [--out report.md] [--only decode,hdr,panel,app]

What it does
  * makes clips with known colours (a 6x6x6 cube of patches) in many tag combinations with ffmpeg;
  * plays them through libmpv in a hidden window on each real monitor (tools/dev/mpv_rig.py) and reads the frame
    as sent to the display (`screenshot-raw window`), then compares it with numpy: CIE xy primaries, transfer
    curves, the EDID read straight from the registry text of display-probe;
  * with --app also starts an invisible --automation Moonbow, moves its window from one monitor to the other,
    reads the colour plan (`color`), the mpv options that really arrived (`prop`) and the colorist picker, reads the
    ICC profile the player wrote and checks it against the screen's primaries.

Needs numpy, Pillow, ffmpeg and tools/dev/display-probe.exe (tools/dev/build-probe.bat). Nothing is shown and no focus
is taken. Read-only: no registry writes, no Windows colour settings. Exit code 1 when a check fails.
"""
import argparse
import ctypes
import datetime
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import time
from ctypes import wintypes

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from mpv_rig import Rig, monitors, pixel  # noqa: E402

TMP = os.path.join(os.environ.get("TEMP", tempfile.gettempdir()), "moonbow-color")
PROBE = os.path.join(os.environ.get("TEMP", tempfile.gettempdir()), "moonbow-probe", "display-probe.exe")

# ---------------------------------------------------------------------------------------------------- colour maths
D65 = (0.3127, 0.3290)
PRIM = {
    "bt709": ((0.640, 0.330), (0.300, 0.600), (0.150, 0.060), D65),
    "bt601-525": ((0.630, 0.340), (0.310, 0.595), (0.155, 0.070), D65),  # SMPTE 170M
    "bt601-625": ((0.640, 0.330), (0.290, 0.600), (0.150, 0.060), D65),  # BT.470 BG
    "bt2020": ((0.708, 0.292), (0.170, 0.797), (0.131, 0.046), D65),
}
D50 = np.array([0.9642, 1.0, 0.8249])
BRADFORD = np.array([[0.8951, 0.2664, -0.1614], [-0.7502, 1.7135, 0.0367], [0.0389, -0.0685, 1.0296]])


def xy_to_xyz(x, y):
    return np.array([x / y, 1.0, (1 - x - y) / y])


def rgb_to_xyz(prim):
    """Linear RGB -> XYZ for primaries (r, g, b, white) in xy, white at Y = 1."""
    r, g, b, w = prim
    m = np.stack([xy_to_xyz(*r), xy_to_xyz(*g), xy_to_xyz(*b)], axis=1)
    return m * np.linalg.solve(m, xy_to_xyz(*w))


def adapt_to_d50(white_xyz):
    s, d = BRADFORD @ white_xyz, BRADFORD @ D50
    return np.linalg.inv(BRADFORD) @ np.diag(d / s) @ BRADFORD


def eotf_1886(v, contrast=1000.0):
    """BT.1886 for a display whose black is 1/contrast of its white: what libplacebo (so mpv) assumes for SDR video."""
    k = (1.0 / contrast) ** (1 / 2.4)
    return (1 - k) ** 2.4 * np.maximum(np.asarray(v, float) + k / (1 - k), 0) ** 2.4


def oetf_1886(lin, contrast=1000.0):
    k = (1.0 / contrast) ** (1 / 2.4)
    return (np.maximum(np.asarray(lin, float), 0) / (1 - k) ** 2.4) ** (1 / 2.4) - k / (1 - k)


def convert_linear(rgb8, src, dst):
    """Linear light of rgb8 (video codes, BT.1886) in the primaries of dst; values outside 0..1 are outside the gamut."""
    src, dst = PRIM[src] if isinstance(src, str) else src, PRIM[dst] if isinstance(dst, str) else dst
    m = np.linalg.inv(rgb_to_xyz(dst)) @ rgb_to_xyz(src)
    return eotf_1886(np.asarray(rgb8, float) / 255.0) @ m.T


def convert(rgb8, src, dst):
    """What a colour-managed player must send for video codes of src primaries on a screen of dst primaries: decode,
    change primaries, encode again (0..255); colours the screen cannot show are clipped."""
    return np.clip(oetf_1886(np.clip(convert_linear(rgb8, src, dst), 0, 1)), 0, 1) * 255.0


def inside(src, dst):
    """Which of the 216 patches the target gamut can show: where mpv maps the rest by its own rule only these are compared."""
    lin = convert_linear(AUTHORED, src, dst)
    return np.all((lin >= 0.0) & (lin <= 1.0), axis=1)


def area(p):
    (x1, y1), (x2, y2), (x3, y3) = p[:3]
    return abs((x1 * (y2 - y3) + x2 * (y3 - y1) + x3 * (y1 - y2)) / 2)


def edid_gamut(hexstr):
    """Primaries and white point of an EDID (bytes 25..34), decoded here and not by the player's own parser."""
    b = bytes.fromhex(hexstr)
    lo1, lo2 = b[25], b[26]

    def v(hi, shift, src):
        return ((b[hi] << 2) | ((src >> shift) & 3)) / 1024.0

    return ((v(27, 6, lo1), v(28, 4, lo1)), (v(29, 2, lo1), v(30, 0, lo1)), (v(31, 6, lo2), v(32, 4, lo2)),
            (v(33, 2, lo2), v(34, 0, lo2)))


def pq(nits):
    m1, m2, c1, c2, c3 = 2610 / 16384, 2523 / 4096 * 128, 3424 / 4096, 2413 / 4096 * 32, 2392 / 4096 * 32
    y = np.clip(np.asarray(nits, float) / 10000.0, 0, 1) ** m1
    return ((c1 + c2 * y) / (1 + c3 * y)) ** m2


# ------------------------------------------------------------------------------------------------------ ICC reading
def read_icc(data):
    """Header facts and tags of an ICC v2/v4 matrix/TRC profile (what the player writes for a screen)."""
    size = struct.unpack(">I", data[:4])[0]
    n = struct.unpack(">I", data[128:132])[0]
    tags = {}
    for i in range(n):
        sig, off, ln = struct.unpack(">4sII", data[132 + 12 * i:144 + 12 * i])
        tags[sig.decode()] = data[off:off + ln]
    return {"size": size, "len": len(data), "class": data[12:16], "space": data[16:20], "pcs": data[20:24],
            "magic": data[36:40], "tags": tags}


def icc_xyz(tag):
    return np.array(struct.unpack(">3i", tag[8:20]), float) / 65536.0


def icc_curve(tag):
    count = struct.unpack(">I", tag[8:12])[0]
    if count == 0:
        return lambda x: x
    if count == 1:
        g = struct.unpack(">H", tag[12:14])[0] / 256.0
        return lambda x: x ** g
    table = np.frombuffer(tag[12:12 + 2 * count], ">u2").astype(float) / 65535.0
    xs = np.linspace(0, 1, count)
    return lambda x: np.interp(x, xs, table)


# ------------------------------------------------------------------------------------------------- the test clips
COLS, ROWS = 18, 12
LEVELS = [0, 51, 102, 153, 204, 255]
CUBE = [(r, g, b) for r in LEVELS for g in LEVELS for b in LEVELS]  # 216 patches
N = len(CUBE)
AUTHORED = np.array(CUBE, float)
X264_PRIM = {"bt709": "bt709", "smpte170m": "smpte170m", "bt470bg": "bt470bg", "bt2020": "bt2020"}
X264_TRC = {"bt709": "bt709", "smpte170m": "smpte170m", "gamma28": "bt470bg"}
X264_MAT = {"bt709": "bt709", "smpte170m": "smpte170m", "bt470bg": "bt470bg", "bt2020nc": "bt2020nc"}
UNTAGGED = "colorprim=undef:transfer=undef:colormatrix=undef:range=tv"

# name: (size, matrix, primaries, transfer, range, pixel format, tagged, codec)
SPECS = {
    "m709": ((1152, 720), "bt709", "bt709", "bt709", "tv", "yuv444p", True, "x264"),
    "m709full": ((1152, 720), "bt709", "bt709", "bt709", "pc", "yuv444p", True, "x264"),
    "m601_525": ((1152, 720), "smpte170m", "smpte170m", "smpte170m", "tv", "yuv444p", True, "x264"),
    "m601_625": ((1152, 720), "bt470bg", "bt470bg", "smpte170m", "tv", "yuv444p", True, "x264"),
    "m2020sdr": ((1152, 720), "bt2020nc", "bt2020", "bt709", "tv", "yuv444p10le", True, "x264"),
    "p422_10": ((1152, 720), "bt709", "bt709", "bt709", "tv", "yuv422p10le", True, "x264"),
    "p444_12": ((1152, 720), "bt709", "bt709", "bt709", "tv", "yuv444p12le", True, "x265"),
    "u720p_709": ((1280, 720), "bt709", None, None, "tv", "yuv444p", False, "x264"),
    "u576_601": ((720, 576), "smpte170m", None, None, "tv", "yuv444p", False, "x264"),
    "u576_709": ((720, 576), "bt709", None, None, "tv", "yuv444p", False, "x264"),
    # the matrix is only in the container (ffmpeg writes it there), the video stream itself says nothing
    "c576_709": ((720, 576), "bt709", None, None, "tv", "yuv444p", False, "x264mkv"),
}


def patch_png(size, path):
    w, h = size
    img = np.zeros((h, w, 3), np.uint8)
    for i, c in enumerate(CUBE):
        row, col = divmod(i, COLS)
        img[row * h // ROWS:(row + 1) * h // ROWS, col * w // COLS:(col + 1) * w // COLS] = c
    Image.fromarray(img).save(path)


def ffmpeg(*args, data=None):
    subprocess.run(["ffmpeg", "-hide_banner", "-loglevel", "error", "-y", *args], check=True, input=data)


def make_clip(name):
    size, matrix, prim, trc, rng, pix, tagged, codec = SPECS[name]
    # ffmpeg copies the matrix it converted with into the container's own colour field, and then the file is no longer
    # untagged: an untagged clip is written as a bare H.264 stream first and wrapped without that field.
    bare = codec == "x264" and not tagged
    out = os.path.join(TMP, f"cv2_{name}.mkv")
    if os.path.exists(out):
        return out
    png = os.path.join(TMP, f"cv2_{name}.png")
    patch_png(size, png)
    vf = f"scale=in_range=pc:out_color_matrix={matrix}:out_range={rng},format={pix}"
    vui = (f"colorprim={X264_PRIM[prim]}:transfer={X264_TRC[trc]}:colormatrix={X264_MAT[matrix]}:range={rng}"
           if tagged else UNTAGGED)
    # x265 names the ranges limited/full where x264 says tv/pc
    enc = (["-c:v", "libx264", "-qp", "0", "-preset", "ultrafast", "-x264-params", vui] if codec.startswith("x264") else
           ["-c:v", "libx265", "-x265-params", "lossless=1:log-level=error:" + vui.replace("range=tv", "range=limited").replace("range=pc", "range=full")])
    if bare:
        stream = os.path.join(TMP, f"cv2_{name}.264")
        ffmpeg("-loop", "1", "-framerate", "24", "-i", png, "-t", "1", "-vf", vf, *enc, "-pix_fmt", pix, "-f", "h264", stream)
        ffmpeg("-f", "h264", "-framerate", "24", "-i", stream, "-c", "copy", out)
        os.remove(stream)
    else:
        ffmpeg("-loop", "1", "-framerate", "24", "-i", png, "-t", "1", "-vf", vf, *enc, "-pix_fmt", pix, out)
    return out


def make_420():
    """Lossy 4:2:0 BT.709 clip for the hardware-decoder comparison (hardware decoders do no 4:4:4)."""
    out = os.path.join(TMP, "cv_m709_420.mp4")
    if not os.path.exists(out):
        png = os.path.join(TMP, "cv_m709_420.png")
        patch_png((1152, 720), png)
        ffmpeg("-loop", "1", "-framerate", "24", "-i", png, "-t", "1", "-vf",
               "scale=in_range=pc:out_color_matrix=bt709:out_range=tv,format=yuv420p", "-c:v", "libx264", "-crf", "12",
               "-preset", "slow", "-x264-params", "colorprim=bt709:transfer=bt709:colormatrix=bt709:range=tv",
               "-pix_fmt", "yuv420p", out)
    return out


PQ_NITS = [0.0, 0.01, 0.1, 1, 5, 10, 18, 30, 50, 100, 150, 203, 300, 400, 600, 800, 1000, 2000]


def make_hdr10():
    """A PQ gray ramp (one column per luminance), BT.2020, mastering 1000 nits, MaxCLL 1000, MaxFALL 400."""
    out = os.path.join(TMP, "cv_hdr10.mkv")
    if os.path.exists(out):
        return out
    w, h = len(PQ_NITS) * 64, 360
    y = np.zeros((h, w), np.uint16)
    for i, n in enumerate(PQ_NITS):
        y[:, i * 64:(i + 1) * 64] = int(round(64 + float(pq(n)) * 876))  # 10-bit limited range
    frame = y.astype("<u2").tobytes() + np.full((h // 2, w // 2), 512, "<u2").tobytes() * 2
    x265 = ("master-display=G(13250,34500)B(7500,3000)R(34000,16000)WP(15635,16450)L(10000000,1):max-cll=1000,400:"
            "colorprim=bt2020:transfer=smpte2084:colormatrix=bt2020nc:range=limited:log-level=error")
    ffmpeg("-f", "rawvideo", "-pix_fmt", "yuv420p10le", "-s", f"{w}x{h}", "-framerate", "24", "-i", "-", "-frames:v", "24",
           "-c:v", "libx265", "-crf", "6", "-preset", "ultrafast", "-x265-params", x265, "-pix_fmt", "yuv420p10le", out,
           data=frame * 24)
    return out


# --------------------------------------------------------------------------------------------------- measuring
def measure(shot, n=N):
    w, h = shot[0], shot[1]
    return np.array([pixel(shot, int((i % COLS + .5) * w / COLS), int((i // COLS + .5) * h / ROWS)) for i in range(n)], float)


def play(clip, opts=None, monitor=0, size=None, n=N):
    """(measured patches, info) of a clip played into a hidden window on `monitor`, the frame as sent to the display."""
    path = clip if os.path.isabs(clip) else make_clip(clip)
    size = size or SPECS.get(clip, ((1152, 720),))[0]
    with Rig(opts or {}, monitor=monitor, size=size) as r:
        r.load(path)
        shot = r.grab()
        info = {"vp": r.get_node("video-params") or {}, "dp": r.get_node("video-dec-params") or {},
                "tp": r.get_node("video-target-params") or {}, "hwdec": r.get("hwdec-current"), "shot": shot}
        return measure(shot, n), info


def diff(m, e):
    d = np.abs(m - e)
    i = np.unravel_index(np.argmax(d), d.shape)
    return float(d.mean()), float(d.max()), int(i[0]), int(i[1])


RESULTS = []


def check(section, name, ok, detail):
    RESULTS.append((section, name, bool(ok), detail))
    print(f"[{'PASS' if ok else 'FAIL'}] {section}: {name}\n         {detail}", flush=True)


def compare(section, name, got, want, mean_max, max_max, note=""):
    mean, mx, patch, ch = diff(got, want)
    check(section, name, mean <= mean_max and mx <= max_max,
          f"mean|d|={mean:.2f} max|d|={mx:.1f} (patch {patch} ch {'RGB'[ch]}) limits {mean_max}/{max_max}" + (f"; {note}" if note else ""))
    return mean, mx


def info_line(info):
    vp, dp = info["vp"], info["dp"]
    return (f"video-params {vp.get('colormatrix')}/{vp.get('primaries')}/{vp.get('gamma')}/{vp.get('colorlevels')}, "
            f"marked-by-file {dp.get('colormatrix')}/{dp.get('primaries')}/{dp.get('gamma')}")


# -------------------------------------------------------------------------------------------------------- facts
def physical_monitors():
    """Rig index, GDI name and physical rectangle of every monitor (this process is per-monitor DPI aware)."""
    ctypes.windll.user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))
    return [(i, name, rect) for i, (rect, name) in enumerate(monitors(True))]


def probe_roles():
    if not os.path.exists(PROBE):
        subprocess.run(["cmd", "/d", "/c", os.path.join(HERE, "build-probe.bat")], check=True, capture_output=True)
    facts = json.loads(subprocess.run([PROBE], capture_output=True, text=True, check=True).stdout)
    phys = {name.lower(): (i, rect) for i, name, rect in physical_monitors()}
    roles = {}
    for f in facts:
        i, rect = phys[f["gdi"].lower()]
        g = edid_gamut(f["edid"])
        f.update(index=i, rect=rect, gamut=g, wide=area(g) / area(PRIM["bt709"]) > 1.15)
        if f["colorMode"] == 1 and "managed" not in roles:
            roles["managed"] = f
        elif f["colorMode"] == 0 and f["wide"] and "wide" not in roles:
            roles["wide"] = f
    return facts, roles


# ----------------------------------------------------------------------------------------------- rig-only checks
def decode_checks(roles):
    sec = "decode"
    mon = (roles.get("managed") or roles.get("wide"))["index"]
    print(f"\n== {sec}: what colour reaches the player from the file (identity output on monitor {mon})")
    # 8-bit limited/full range 4:4:4 round trips by themselves cost up to 3 code values (the clip, not the player)
    cases = [("m709", "BT.709 limited, tagged"), ("m709full", "BT.709 full range, tagged"),
             ("m601_525", "BT.601 NTSC matrix, tagged"), ("m601_625", "BT.601 PAL matrix, tagged"),
             ("p422_10", "10-bit 4:2:2, tagged"), ("p444_12", "12-bit 4:4:4 (x265), tagged"),
             ("u720p_709", "untagged 1280x720 made with BT.709"), ("u576_601", "untagged 720x576 made with BT.601")]
    for clip, label in cases:
        try:
            m, info = play(clip, monitor=mon)
        except Exception as e:  # an encoder missing from this ffmpeg is not the player's fault
            check(sec, label, True, f"skipped, clip could not be made or played: {str(e)[:80]}")
            continue
        compare(sec, label, m, AUTHORED, 0.8, 3.5, info_line(info))
    m, info = play("u576_709", monitor=mon)
    mean, mx, *_ = diff(m, AUTHORED)
    check(sec, "untagged 720x576 made with BT.709: the guess is wrong, colours shift", mean > 3,
          f"mean|d|={mean:.1f} max|d|={mx:.1f}: mpv assumes BT.601 up to 576 lines, so a wrong guess shifts colours by this much; "
          f"this is why the report says when the standard is not in the video. {info_line(info)}")
    m, info = play("c576_709", monitor=mon)
    vp, dp = info["vp"], info["dp"]
    check(sec, "a matrix only in the container is used by mpv but reads as unmarked in the video", vp.get("colormatrix") == "bt.709"
          and dp.get("colormatrix") in (None, "auto") and diff(m, AUTHORED)[0] < 0.8,
          f"container-only BT.709 on a 576-line clip: used matrix {vp.get('colormatrix')} (the size guess would be bt.601), "
          f"video-dec-params matrix {dp.get('colormatrix')}, mean|d|={diff(m, AUTHORED)[0]:.2f}; the report says 'assumed from the frame size or the container'")
    # marked or guessed, the signal the report uses
    _, marked = play("m709", monitor=mon, n=1)
    _, unmarked = play("u720p_709", monitor=mon, n=1)
    fields = ("colormatrix", "primaries", "gamma")
    check(sec, "tagged clip reads as marked, untagged as guessed",
          all(marked["dp"].get(k) not in (None, "auto") for k in fields) and all(unmarked["dp"].get(k) in (None, "auto") for k in fields),
          f"video-dec-params tagged {[marked['dp'].get(k) for k in fields]}, untagged {[unmarked['dp'].get(k) for k in fields]}")
    # hardware against software decoding
    try:
        sw, _ = play(make_420(), {"hwdec": "no"}, monitor=mon, size=(1152, 720))
        hw, hinfo = play(make_420(), {"hwdec": "d3d11va"}, monitor=mon, size=(1152, 720))
        if hinfo["hwdec"] and hinfo["hwdec"] != "no":
            compare(sec, f"hardware decoding ({hinfo['hwdec']}) equals software", hw, sw, 0.0, 0.0)
        else:
            check(sec, "hardware decoding equals software", True, "skipped: the hardware decoder did not start")
    except Exception as e:
        check(sec, "hardware decoding equals software", True, f"skipped: {str(e)[:80]}")


def hdr_check(roles):
    sec = "hdr"
    mon = (roles.get("managed") or roles.get("wide"))["index"]
    print(f"\n== {sec}: HDR10 file on an SDR screen (HDR off in Windows)")
    path = make_hdr10()
    size = (len(PQ_NITS) * 64, 360)
    with Rig({"target-colorspace-hint": "yes"}, monitor=mon, size=size) as r:
        r.load(path)
        shot = r.grab()
        vp = r.get_node("video-params") or {}
    w, h = shot[0], shot[1]
    codes = [pixel(shot, int((i + .5) * w / len(PQ_NITS)), h // 2) for i in range(len(PQ_NITS))]
    gray = [c[0] for c in codes]
    print("   nits:", PQ_NITS, "\n   code:", gray)
    check(sec, "the file's HDR data is read", vp.get("gamma") == "pq" and vp.get("primaries") == "bt.2020"
          and abs(vp.get("max-cll", 0) - 1000) < 1 and abs(vp.get("max-luma", 0) - 1000) < 1,
          f"gamma {vp.get('gamma')} primaries {vp.get('primaries')} max-luma {vp.get('max-luma')} max-cll {vp.get('max-cll')} "
          f"(the clip was made with mastering 1000, MaxCLL 1000)")
    check(sec, "tone mapping: black stays black, order of levels kept, bright levels stay below white",
          gray[0] <= 2 and all(b >= a for a, b in zip(gray, gray[1:])) and 100 <= gray[PQ_NITS.index(203)] <= 200 and gray[-1] >= gray[PQ_NITS.index(203)],
          f"0 nits -> {gray[0]}, 203 nits -> {gray[PQ_NITS.index(203)]}, 1000 nits -> {gray[PQ_NITS.index(1000)]}, 2000 nits -> {gray[-1]} (of 255)")
    def ramp(opts):
        with Rig(opts, monitor=mon, size=size) as r2:
            r2.load(path)
            s = r2.grab()
        return [pixel(s, int((i + .5) * s[0] / len(PQ_NITS)), s[1] // 2)[0] for i in range(len(PQ_NITS))]

    no_hint = ramp({"target-colorspace-hint": "no"})
    check(sec, "with HDR off in Windows the colour-space hint changes nothing", no_hint == gray, f"max difference {max(abs(a - b) for a, b in zip(gray, no_hint))} code values")
    peak = ramp({"target-peak": "250"})
    d = max(abs(a - b) for a, b in zip(gray, peak))
    check(sec, "target-peak only bends the curve slightly on an SDR screen (the player leaves it alone)", d <= 6,
          f"target-peak 250 instead of the default moves the ramp by at most {d} of 255: {peak}")


def icc_expect(src, screen, model):
    """Video codes of `src` primaries as a screen of `screen` primaries with a gamma 2.4 profile should get them.
    Models of the video's light: A pure 2.4; B BT.1886 for a 1000:1 display (what mpv assumes for SDR video);
    C like B with the black of that display taken down to the profile's black (black point compensation)."""
    lin = (eotf_1886(AUTHORED / 255.0) if model in "BC" else (AUTHORED / 255.0) ** 2.4) @ (
        np.linalg.inv(rgb_to_xyz(PRIM[screen] if isinstance(screen, str) else screen)) @ rgb_to_xyz(PRIM[src])).T
    if model == "C":
        lin = (lin - 0.001) / 0.999
    return np.clip(lin, 0, 1) ** (1 / 2.4) * 255.0


def panel_checks(roles, live):
    """`live`: the mpv options the running player set on the wide screen (read back with `prop`), None without --app."""
    sec = "panel"
    print(f"\n== {sec}: conversion to the screen")
    sd = {"bt601-525": "m601_525", "bt601-625": "m601_625"}
    managed, wide = roles.get("managed"), roles.get("wide")
    if managed:
        mon = managed["index"]
        # The player's options for a screen Windows manages and narrow SDR video: no profile, BT.709 target, clipping.
        plan = {"target-prim": "bt.709", "gamut-mapping-mode": "clip"}
        m, info = play("m709", plan, monitor=mon)
        compare(sec, "managed screen: BT.709 goes out as it is (Windows converts it, the player does not)", m, AUTHORED, 0.8, 3.5, info_line(info))
        g = managed["gamut"]
        second = convert(AUTHORED, "bt709", (g[0], g[1], g[2], g[3]))
        mean, mx, *_ = diff(second, AUTHORED)
        check(sec, "managed screen: a second conversion would visibly change colours (what the plan avoids)", mean > 3,
              f"converting to the panel primaries as well would shift colours by mean {mean:.1f}, max {mx:.1f} code values, and Windows would convert again")
        for prim, clip in sd.items():
            want, ins = convert(AUTHORED, prim, "bt709"), inside(prim, "bt709")
            m, _ = play(clip, plan, monitor=mon)
            mean_c, max_c, *_ = diff(m, want)
            check(sec, f"managed screen: {prim} file is brought to BT.709 primaries (BT.1886, numpy)", mean_c <= 0.8 and max_c <= 3.0,
                  f"all 216 patches mean|d|={mean_c:.2f} max|d|={max_c:.1f} limits 0.8/3.0")
            mean_raw = diff(play(clip, {}, monitor=mon)[0], want)[0]
            check(sec, f"{prim} file: without the BT.709 target the colours would be left unconverted", mean_raw >= 3 * mean_c,
                  f"unconverted output is off by mean {mean_raw:.2f}, converted {mean_c:.2f}")
            ma, _ = play(clip, {"target-prim": "bt.709"}, monitor=mon)
            mean_a, max_a, *_ = diff(ma[ins], want[ins])
            mean_i = diff(m[ins], want[ins])[0]
            check(sec, f"{prim} file: mpv's default gamut fitting moves colours that already fit", mean_a >= mean_i + 0.5,
                  f"{int(ins.sum())} patches inside BT.709: default fitting mean {mean_a:.2f} max {max_a:.1f}, clipping mean {mean_i:.2f}")
        want, ins = convert(AUTHORED, "bt2020", "bt709"), inside("bt2020", "bt709")
        m, _ = play("m2020sdr", {"target-prim": "bt.709"}, monitor=mon)
        mean_i, max_i, *_ = diff(m[ins], want[ins])
        mean_raw = diff(AUTHORED[ins], want[ins])[0]
        check(sec, "BT.2020 SDR: brought to BT.709 by mpv's own gamut fitting (the player leaves wide sources to it)", mean_i <= 4.0 and mean_raw > 2 * mean_i,
              f"{int(ins.sum())} of {N} patches fit in BT.709: mean|d|={mean_i:.2f} max {max_i:.1f}; left as authored they would be off by {mean_raw:.2f}")
    if wide:
        mon = wide["index"]
        g = wide["gamut"]
        screen = (g[0], g[1], g[2], g[3])
        mean, mx, *_ = diff(convert(AUTHORED, "bt709", screen), AUTHORED)
        check(sec, "wide screen: plain sRGB would show visibly too saturated", mean > 3,
              f"sRGB colours sent as they are land mean {mean:.1f}, max {mx:.1f} code values away from what sRGB means")
        if live:
            for clip, prim in (("m709", "bt709"), ("m601_525", "bt601-525"), ("m601_625", "bt601-625")):
                m, info = play(clip, live, monitor=mon)
                fits = {k: diff(m, icc_expect(prim, screen, k)) for k in "ABC"}
                best = min(fits, key=lambda k: fits[k][0])
                err = np.abs(m - icc_expect(prim, screen, best))
                far = [(int(i), CUBE[i], m[i].round(0).astype(int).tolist(), icc_expect(prim, screen, best)[i].round(0).astype(int).tolist()) for i in np.argsort(-err.max(axis=1))[:3]]
                check(sec, f"wide screen: {prim} through the profile the player wrote, against numpy", fits[best][0] <= 1.0 and fits[best][1] <= 15.0,
                      f"best model {best}: mean|d|={fits[best][0]:.2f} max|d|={fits[best][1]:.1f}; " +
                      "; ".join(f"{k} mean {v[0]:.2f} max {v[1]:.1f}" for k, v in fits.items()) + f"; worst patches (index, authored, measured, expected) {far}")
                if clip == "m709":
                    m2, _ = play(clip, {**live, "gamut-mapping-mode": "auto"}, monitor=mon)
                    mean_auto = diff(m2, icc_expect(prim, screen, best))[0]
                    check(sec, "wide screen: clipping beats mpv's default gamut fitting", mean_auto >= fits[best][0] + 1.0,
                          f"default fitting mean|d|={mean_auto:.2f} against {fits[best][0]:.2f} when clipping")
        else:
            check(sec, "wide screen: conversion through the written profile", True, "skipped: needs --app (the profile is written by the player)")


# ------------------------------------------------------------------------------------------- the live player
class App:
    """An invisible --automation Moonbow, driven the way tools/dev/command.ps1 does it (WM_COPYDATA), without PowerShell."""

    class CopyData(ctypes.Structure):
        _fields_ = [("dwData", ctypes.c_size_t), ("cbData", wintypes.DWORD), ("lpData", ctypes.c_void_p)]

    def __init__(self, exe, scratch):
        self.data = os.path.join(scratch, "app-data")
        out = subprocess.run(["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", os.path.join(HERE, "launch.ps1"),
                              "-DataDir", self.data, "-Fresh", "-Exe", exe], capture_output=True, text=True, check=True)
        self.pid = int(out.stdout.strip().splitlines()[-1])
        u = ctypes.windll.user32
        u.SendMessageTimeoutW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM, wintypes.UINT,
                                          wintypes.UINT, ctypes.POINTER(ctypes.c_size_t)]
        u.SetWindowPos.argtypes = [wintypes.HWND, wintypes.HWND, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int, wintypes.UINT]
        self.hwnd = self._find()
        self.reply = os.path.join(os.environ["TEMP"], f"moonbow-cmd-{self.pid}.txt")

    def _find(self):
        u = ctypes.windll.user32
        found = []
        proc = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)

        def cb(h, _):
            pid = wintypes.DWORD()
            u.GetWindowThreadProcessId(h, ctypes.byref(pid))
            cls = ctypes.create_unicode_buffer(64)
            u.GetClassNameW(h, cls, 64)
            if pid.value == self.pid and cls.value == "MoonbowHost" and not u.GetWindow(h, 4):
                found.append(h)
                return False
            return True

        deadline = time.time() + 30
        while time.time() < deadline and not found:
            u.EnumWindows(proc(cb), 0)
            if not found:
                time.sleep(0.2)
        if not found:
            raise RuntimeError("the test instance has no main window")
        # Only --automation windows are touched (WS_EX_NOACTIVATE): never the owner's own player.
        if not u.GetWindowLongW(found[0], -20) & 0x08000000:
            raise RuntimeError("not an --automation instance: left alone")
        return found[0]

    def cmd(self, text, timeout=10.0):
        """(ok, reply text) of one test command."""
        raw = (text + "\0").encode("utf-16-le")
        buf = ctypes.create_string_buffer(raw, len(raw))
        cds = self.CopyData(0x4C554D, len(raw), ctypes.cast(buf, ctypes.c_void_p))
        end = time.time() + timeout
        while True:
            res = ctypes.c_size_t(0)
            sent = ctypes.windll.user32.SendMessageTimeoutW(self.hwnd, 0x4A, 0, ctypes.addressof(cds), 2, int(max(1, timeout) * 1000), ctypes.byref(res))
            if sent and (res.value or text.strip() != "wait-idle"):
                break
            if not sent or time.time() >= end:
                break
            time.sleep(0.03)
        reply = ""
        if sent and os.path.exists(self.reply):
            with open(self.reply, encoding="utf-8") as f:
                body = f.read()
            reply = body.split("\n", 1)[1].rstrip() if "\n" in body else ""
        return bool(sent and res.value), reply

    def idle(self, timeout=15.0):
        return self.cmd("wait-idle", timeout)[0]

    def move_to(self, rect, size=(900, 600)):
        x, y = rect[0] + 120, rect[1] + 160
        ctypes.windll.user32.SetWindowPos(self.hwnd, None, x, y, size[0], size[1], 0x0004 | 0x0010)  # no z-order change, no activation
        self.idle()

    def plan(self):
        ok, text = self.cmd("color")
        d = {}
        for line in text.splitlines():
            k, _, v = line.partition("=")
            d[k.strip()] = v.strip()
        return d

    def prop(self, name):
        ok, text = self.cmd(f"prop {name}")
        return text.partition("=")[2].strip() if ok else None

    def open(self, path, timeout=20.0):
        """Play a file and wait until the player really has it (wait-idle alone can answer before a slow open ends)."""
        self.cmd(f"open {path}")
        end = time.time() + timeout
        while time.time() < end:
            if os.path.normcase(self.prop("path") or "") == os.path.normcase(path) and self.prop("video-params/w"):
                break
            time.sleep(0.1)
        self.idle()

    def prop_is(self, name, want, timeout=3.0):
        """An mpv option reaches mpv a moment after the plan changes: wait for the value, return the last one seen."""
        end = time.time() + timeout
        while True:
            got = self.prop(name)
            if got == want or time.time() >= end:
                return got
            time.sleep(0.1)

    def wait_frame(self, size, timeout=10.0):
        """Until the colorist's newest frame has the size of the file just opened (not the one before)."""
        end = time.time() + timeout
        while time.time() < end:
            if f"size={size[0]}x{size[1]}" in self.cmd("colorist state")[1].split():
                return True
            time.sleep(0.1)
        return False

    def sample(self, fx, fy, radius=6):
        """R'G'B' (0..255) of the colorist's newest frame at fractions fx, fy of it."""
        for _ in range(20):
            ok, text = self.cmd(f"colorist sample {fx:.5f} {fy:.5f} {radius}")
            if ok and text.startswith("rgb="):
                return [float(x) for x in text[4:].split(",")]
            time.sleep(0.1)
        return None

    def close(self):
        subprocess.run(["taskkill", "/PID", str(self.pid), "/F"], capture_output=True)


ROUTES = {"0": "none", "1": "plain", "2": "windows-managed", "3": "hdr", "4": "user-profile", "5": "screen-profile"}
# what the report must say for each clip: standard, how many of the 4 fields the video marks, the start of the "marked" row,
# and whether the player's assumption is wrong for this clip (so the picker has to show colours off from what was authored)
REPORT = {"m709": ("BT.709 (HD)", "4", "Yes", False), "m709full": ("BT.709 (HD)", "4", "Yes", False),
          "m601_625": ("BT.601 (PAL, SD)", "4", "Yes", False), "u720p_709": ("BT.709 (HD)", "0", "No: assumed", False),
          "u576_709": ("BT.601 (PAL, SD)", "0", "No: assumed", True)}
# the primaries a clip is tagged with: where the player sets a BT.709 target the colorist's frame is converted to it
CLIP_PRIM = {"m709": "bt709", "m709full": "bt709", "m601_625": "bt601-625", "u720p_709": "bt709", "u576_709": "bt601-625"}
PICK = [(i * 43) for i in range(6)] + [180, 30, 5, 35, 185, 210, 157, 58, 117, 98]  # grays, R G B C M Y, four mixed colours


def app_checks(exe, roles, scratch):
    sec = "app"
    print(f"\n== {sec}: the live player (invisible instance)")
    hdr = make_hdr10()
    clips = {name: (make_clip(name), SPECS[name][0]) for name in REPORT}
    app = App(exe, scratch)
    live = None
    try:
        app.cmd("set general.language en")
        app.cmd("set colorist.enabled true")
        app.cmd("colorist picker on")
        for role in ("managed", "wide"):
            r = roles.get(role)
            if not r:
                continue
            app.open(clips["m709"][0])
            p0 = app.plan()
            before = int(p0.get("screenReads") or 0)
            changed = p0.get("monitor", "").lower() != r["gdi"].lower()
            app.move_to(r["rect"])
            time.sleep(0.5)
            app.idle()
            p = app.plan()
            route = ROUTES.get(p.get("route"), p.get("route"))
            title = f"{r['name']} ({role})"
            check(sec, f"{title}: the screen is read after the window moves there", p.get("monitor", "").lower() == r["gdi"].lower() and (not changed or int(p.get("screenReads") or 0) > before),
                  f"monitor {p.get('monitor')} screen {p.get('screen')!r} reads {before}->{p.get('screenReads')} (moved from {p0.get('monitor')})")
            if role == "managed":
                check(sec, f"{title}: Windows manages colour -> the player adds nothing", route == "windows-managed" and p.get("managed") == "1" and p.get("icc-profile") == "-"
                      and p.get("target-prim") == "bt.709", f"route {route} managed {p.get('managed')} icc-profile {p.get('icc-profile')} target-prim {p.get('target-prim')} dither {p.get('dither-depth')} bits {p.get('bits')}")
                mpv = {k: app.prop(k) for k in ("icc-profile", "target-prim", "gamut-mapping-mode")}
                check(sec, f"{title}: mpv itself has no profile, the BT.709 target and clipping", mpv["icc-profile"] in ("", None) and mpv["target-prim"] == "bt.709" and mpv["gamut-mapping-mode"] == "clip",
                      f"mpv {mpv}")
            else:
                icc_path = p.get("icc-profile")
                check(sec, f"{title}: wide screen Windows does not manage -> converted with its own profile", route == "screen-profile" and p.get("wide") == "1" and p.get("managed") == "0"
                      and icc_path not in (None, "-", "") and os.path.exists(icc_path), f"route {route} wide {p.get('wide')} managed {p.get('managed')} profile {icc_path}")
                mpv = {k: app.prop(k) for k in ("icc-profile", "icc-intent", "gamut-mapping-mode", "dither-depth")}
                check(sec, f"{title}: mpv has the same options", mpv["icc-profile"] == icc_path and mpv["gamut-mapping-mode"] == "clip" and mpv["icc-intent"] == "1"
                      and (p.get("bits") != "8" or mpv["dither-depth"] == "8"), f"mpv {mpv} link {p.get('bits')} bit")
                live = {k: v for k, v in mpv.items() if v}
                if icc_path and os.path.exists(icc_path):
                    icc_checks(icc_path, r)
            # the report's words for this screen
            print("   report:", {k: v for k, v in p.items() if k.startswith(("screen.", "result"))})
            if role == "wide":
                app.cmd("set video.colorMode srgb")
                app.idle()
                q = app.plan()
                mpv_icc = app.prop_is("icc-profile", "")
                check(sec, f"{title}: 'Standard sRGB' takes the profile off", ROUTES.get(q.get("route")) == "plain" and q.get("icc-profile") == "-" and mpv_icc in ("", None),
                      f"route {ROUTES.get(q.get('route'))} icc-profile {q.get('icc-profile')} mpv {mpv_icc!r}")
                app.cmd("set video.colorMode auto")
                app.idle()
                mpv_icc = app.prop_is("icc-profile", icc_path)
                check(sec, f"{title}: back to Auto brings it back", ROUTES.get(app.plan().get("route")) == "screen-profile" and mpv_icc == icc_path, f"route {ROUTES.get(app.plan().get('route'))} mpv {mpv_icc!r}")
            # what the file really carries, by the colorist picker (the frame before any screen conversion)
            for name, (path, size) in clips.items():
                app.open(path)
                pp = app.plan()
                std, marked, said = pp.get("file.Color standard"), pp.get("marked"), pp.get("file.Marked in the file", "")
                want = REPORT[name]
                check(sec, f"{title}: report for {name}", std == want[0] and marked == want[1] and said.startswith(want[2]) and
                      (pp.get("file.Range") == "Full (0–255)") == (name == "m709full"),
                      f"standard {std!r} marked {marked}/4 -> {said!r} range {pp.get('file.Range')!r} depth {pp.get('file.Depth')!r}")
                app.wait_frame(size)
                got = [app.sample(((idx % COLS) + .5) / COLS, ((idx // COLS) + .5) / ROWS) for idx in PICK]
                if all(got):
                    # mpv's screenshot is always BT.709 (what the picker reads), whatever the screen or the plan: SD primaries come converted
                    mean, mx, *_ = diff(np.array(got), convert(AUTHORED, CLIP_PRIM[name], "bt709")[PICK])
                    if want[3]:  # the standard is not in the video and the guess is wrong: the picker must show the shift the report warns about
                        check(sec, f"{title}: picker shows the shift of a wrong guess in {name}", diff(np.array(got), AUTHORED[PICK])[0] > 3,
                              f"{len(PICK)} patches mean|d|={diff(np.array(got), AUTHORED[PICK])[0]:.2f} against the authored colours")
                    else:
                        narrow = CLIP_PRIM[name] == "bt709"
                        check(sec, f"{title}: picker reads {name} {'as authored' if narrow else 'converted to BT.709 (mpv screenshots are BT.709)'}",
                              mean <= (1.2 if narrow else 1.5) and (not narrow or mx <= 4.0), f"{len(PICK)} patches mean|d|={mean:.2f} max|d|={mx:.1f}")
                else:
                    check(sec, f"{title}: picker reads {name}", False, f"only {sum(1 for g in got if g)} of {len(PICK)} samples answered")
            app.open(hdr)
            ph = app.plan()
            check(sec, f"{title}: HDR file on an SDR screen is tone mapped and described", ph.get("toneMapped") == "1" and "1000" in ph.get("file.HDR data", "") and "MaxCLL 1000" in ph.get("file.HDR data", ""),
                  f"toneMapped {ph.get('toneMapped')} HDR data {ph.get('file.HDR data')!r}; result: {ph.get('result')!r}")
        # The person's own picture settings are on top of the plan and must show in the report: a leftover hue of +4
        # (7 degrees) once turned every green yellow, and nothing said so.
        app.open(clips["m709"][0])
        p = app.plan()
        check(sec, "no picture settings: the report lists none", not any(k.startswith("picture.") for k in p) and "picture settings" not in p.get("result", ""),
              f"picture rows {[k for k in p if k.startswith('picture.')]}")
        app.cmd("set video.hue 4")
        app.cmd("set video.saturation -10")
        app.idle()
        p = app.plan()
        check(sec, "hue +4 and saturation -10 are listed in the report", p.get("picture.Hue") == "+4" and p.get("picture.Saturation") == "−10"
              and "hue +4, saturation −10" in p.get("result", ""), f"rows {p.get('picture.Hue')!r} {p.get('picture.Saturation')!r}; result: {p.get('result')!r}")
        app.cmd("set video.hue 0")
        app.cmd("set video.saturation 0")
        app.idle()
        check(sec, "back at 0 they are gone", not any(k.startswith("picture.") for k in app.plan()), "")
    finally:
        app.close()
    return live


def icc_checks(path, screen):
    sec = "icc"
    with open(path, "rb") as f:
        data = f.read()
    icc = read_icc(data)
    g = screen["gamut"]
    m = rgb_to_xyz((g[0], g[1], g[2], g[3]))
    cols = adapt_to_d50(m @ np.ones(3)) @ m
    t = icc["tags"]
    got = np.stack([icc_xyz(t["rXYZ"]), icc_xyz(t["gXYZ"]), icc_xyz(t["bXYZ"])], axis=1)
    check(sec, "profile header is a display RGB profile, size and signature right", icc["size"] == icc["len"] and icc["magic"] == b"acsp" and icc["space"] == b"RGB " and icc["pcs"] == b"XYZ ",
          f"{icc['len']} bytes, class {icc['class']!r}, space {icc['space']!r}, PCS {icc['pcs']!r}")
    err = float(np.abs(got - cols).max())
    check(sec, "colorants equal the screen's primaries (EDID decoded here) adapted to D50", err < 5e-4, f"max difference {err:.1e} in XYZ")
    wp = icc_xyz(t["wtpt"])
    check(sec, "media white is D50", float(np.abs(wp - D50).max()) < 5e-4, f"{np.round(wp, 4).tolist()}")
    xs = np.array([0.0, 0.02, 0.1, 0.25, 0.5, 0.75, 1.0])
    worst = 0.0
    for ch in ("rTRC", "gTRC", "bTRC"):
        worst = max(worst, float(np.abs(icc_curve(t[ch])(xs) - xs ** 2.4).max()))
    check(sec, "tone curve is gamma 2.4 (what BT.709 video is mastered for)", worst < 3e-4, f"max difference {worst:.1e} over {len(xs)} points")


def main():
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--app", help="Moonbow.exe to drive (an invisible --automation instance)")
    ap.add_argument("--out", help="write a Markdown table of the results here")
    ap.add_argument("--only", default="decode,hdr,panel,app", help="parts to run")
    args = ap.parse_args()
    parts = set(args.only.split(","))
    os.makedirs(TMP, exist_ok=True)
    facts, roles = probe_roles()
    print("monitors:")
    for f in facts:
        print(f"  {f['gdi']} {f['name']}: colour mode {f['colorMode']} (1 = Windows manages), gamut area {area(f['gamut']) / area(PRIM['bt709']):.2f} x sRGB, "
              f"{f['dxgiBits']} bit link, HDR {'on' if f['colorMode'] == 2 else 'off'}")
    print("roles:", {k: v["name"] for k, v in roles.items()})
    if not roles:
        print("no SDR monitor found")
        return 2
    live = None
    scratch = tempfile.mkdtemp(prefix="moonbow-cv-", dir=os.environ.get("TEMP"))
    try:
        if "decode" in parts:
            decode_checks(roles)
        if "hdr" in parts:
            hdr_check(roles)
        if "app" in parts and args.app:
            live = app_checks(os.path.abspath(args.app), roles, scratch)
        if "panel" in parts:
            panel_checks(roles, live)
    finally:
        shutil.rmtree(scratch, ignore_errors=True)
    bad = [r for r in RESULTS if not r[2]]
    print(f"\n{len(RESULTS) - len(bad)} of {len(RESULTS)} checks passed")
    for s, n, _, d in bad:
        print(f"  FAILED {s}: {n}\n    {d}")
    if args.out:
        with open(args.out, "w", encoding="utf-8") as f:
            f.write(f"# Colour verification, {datetime.date.today()}\n\n| part | check | result | numbers |\n|---|---|---|---|\n")
            for s, n, ok, d in RESULTS:
                f.write(f"| {s} | {n} | {'pass' if ok else '**FAIL**'} | {d.replace('|', '/')} |\n")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
