"""Lists which colour-related options the shipped libmpv-2.dll has, with type, default and choices.

    python -I tools/dev/mpv-options.py [dll folder] [regex]

Loads the DLL with vo=null (no window, nothing played); `option-info/<name>/...` answers for
every option. Use it after every libmpv update to see what appeared or went away.
"""
import ctypes
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
DEFAULT_DIR = os.path.normpath(os.path.join(HERE, "..", "..", "third_party", "mpv"))
PATTERN = (r"icc|target-|tone-mapping|gamut|hdr|dither|levels|d3d11|colorspace|srgb|peak|contrast|"
           r"inverse|colormatrix|primaries|gamma|sdr|vf-|video-output|blend-subtitles|lut|sigmoid|treat|"
           r"deband|swapchain|vo$|gpu-api|gpu-context|libplacebo|opengl-pbo|allow-delayed")


def main():
    folder = sys.argv[1] if len(sys.argv) > 1 else DEFAULT_DIR
    pattern = re.compile(sys.argv[2] if len(sys.argv) > 2 else PATTERN)
    os.add_dll_directory(folder)
    mpv = ctypes.CDLL(os.path.join(folder, "libmpv-2.dll"))
    mpv.mpv_create.restype = ctypes.c_void_p
    for fn in ("mpv_set_option_string", "mpv_get_property_string"):
        getattr(mpv, fn).argtypes = [ctypes.c_void_p, ctypes.c_char_p] + ([ctypes.c_char_p] if "set" in fn else [])
    mpv.mpv_get_property_string.restype = ctypes.c_void_p
    mpv.mpv_free.argtypes = [ctypes.c_void_p]
    mpv.mpv_initialize.argtypes = [ctypes.c_void_p]
    h = mpv.mpv_create()
    for k, v in (("vo", "null"), ("ao", "null"), ("config", "no"), ("terminal", "no"), ("idle", "yes")):
        mpv.mpv_set_option_string(h, k.encode(), v.encode())
    if mpv.mpv_initialize(h) < 0:
        sys.exit("mpv_initialize failed")

    def get(name):
        p = mpv.mpv_get_property_string(h, name.encode())
        if not p:
            return None
        try:
            return ctypes.string_at(p).decode("utf-8", "replace")
        finally:
            mpv.mpv_free(p)

    print("mpv-version:", get("mpv-version"), "| ffmpeg:", get("ffmpeg-version"), "| libass:", get("libass-version"))
    raw = get("options") or ""
    names = json.loads(raw) if raw.startswith("[") else [n for n in raw.split(",") if n]  # a list comes as text
    print(len(names), "options in total")
    for n in sorted(names):
        if not pattern.search(n):
            continue
        t = get(f"option-info/{n}/type")
        d = get(f"option-info/{n}/default-value")
        lo, hi = get(f"option-info/{n}/min"), get(f"option-info/{n}/max")
        ch = get(f"option-info/{n}/choices")
        extra = f" choices={json.loads(ch)}" if ch and ch.startswith("[") else ""
        extra += f" range={lo}..{hi}" if lo is not None and hi is not None else ""
        print(f"{n:38} {t or '?':22} default={d!r}{extra}")


if __name__ == "__main__":
    main()
