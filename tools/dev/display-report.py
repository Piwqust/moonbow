"""Reads the JSON of tools/dev/display-probe.exe and prints what is known about each monitor.

    display-probe.exe > probe.json && python -I tools/dev/display-report.py probe.json

An independent EDID parser (the C++ one is src/video/DisplayColor.cpp): the tests there use its numbers.
Read-only; the registry is only read.
"""
import json
import sys

try:
    import winreg
except ImportError:  # not Windows
    winreg = None

SRGB = ((0.640, 0.330), (0.300, 0.600), (0.150, 0.060))
P3 = ((0.680, 0.320), (0.265, 0.690), (0.150, 0.060))
BT2020 = ((0.708, 0.292), (0.170, 0.797), (0.131, 0.046))
D65 = (0.3127, 0.3290)
COLORIMETRY = ["xvYCC601", "xvYCC709", "sYCC601", "opYCC601", "opRGB", "BT2020cYCC", "BT2020YCC", "BT2020RGB"]
DXGI_SPACES = {0: "sRGB (SDR)", 12: "HDR10 (PQ, BT.2020)", 2: "scRGB (linear)"}


def parse_edid(b):
    if len(b) < 128 or b[:8] != bytes([0, 255, 255, 255, 255, 255, 255, 0]):
        return None
    m = (b[8] << 8) | b[9]
    out = {
        "maker": "".join(chr(((m >> s) & 31) + 64) for s in (10, 5, 0)),
        "product": b[10] | (b[11] << 8),
        "serial": int.from_bytes(b[12:16], "little"),
        "week": b[16],
        "year": 1990 + b[17],
        "version": f"{b[18]}.{b[19]}",
        "digital": bool(b[20] & 0x80),
        "depth": {1: 6, 2: 8, 3: 10, 4: 12, 5: 14, 6: 16}.get((b[20] >> 4) & 7),
        "cm": (b[21], b[22]),
        "gamma": (b[23] + 100) / 100 if b[23] != 255 else None,
        "names": [],
        "ranges": None,
    }
    lo = (b[25], b[26])

    def xy(hi, a, shift):
        return ((hi << 2) | ((a >> shift) & 3)) / 1024

    out["red"] = (xy(b[27], lo[0], 6), xy(b[28], lo[0], 4))
    out["green"] = (xy(b[29], lo[0], 2), xy(b[30], lo[0], 0))
    out["blue"] = (xy(b[31], lo[1], 6), xy(b[32], lo[1], 4))
    out["white"] = (xy(b[33], lo[1], 2), xy(b[34], lo[1], 0))
    out["srgbFlag"] = bool(b[24] & 0x04)
    for off in (54, 72, 90, 108):
        d = b[off:off + 18]
        if d[0] == 0 and d[1] == 0:
            if d[3] == 0xFC:
                out["names"].append(d[5:18].split(b"\n")[0].decode("ascii", "replace").strip())
            if d[3] == 0xFD:
                out["ranges"] = {"vHz": (d[5], d[6]), "hKHz": (d[7], d[8]), "maxPixelMHz": d[9] * 10}
        elif off == 54:
            pixel = int.from_bytes(d[0:2], "little") * 10  # kHz
            ha = d[2] | ((d[4] & 0xF0) << 4)
            va = d[5] | ((d[7] & 0xF0) << 4)
            hb = d[3] | ((d[4] & 0x0F) << 8)
            vb = d[6] | ((d[7] & 0x0F) << 4)
            ht, vt = ha + hb, va + vb
            out["preferred"] = {"w": ha, "h": va, "hz": round(pixel * 1000 / (ht * vt), 2) if ht * vt else 0}
    out["blocks"] = []
    for i in range(1, min(b[126], len(b) // 128 - 1) + 1):
        blk = b[128 * i:128 * (i + 1)]
        info = {"tag": blk[0], "kind": {0x02: "CTA-861", 0x70: "DisplayID"}.get(blk[0], hex(blk[0]))}
        if blk[0] == 0x02:
            end = blk[2]
            p = 4
            blocks = []
            while p < end:
                tag, ln = blk[p] >> 5, blk[p] & 31
                data = blk[p + 1:p + 1 + ln]
                if tag == 7 and data:
                    ext = data[0]
                    if ext == 5 and len(data) >= 3:  # colorimetry
                        info["colorimetry"] = [n for i2, n in enumerate(COLORIMETRY) if data[1] >> i2 & 1]
                    elif ext == 6 and len(data) >= 3:  # HDR static metadata
                        eotf = data[1]
                        hdr = {"eotf": [n for i2, n in enumerate(["SDR", "HDR (traditional)", "PQ", "HLG"]) if eotf >> i2 & 1]}
                        if len(data) >= 4:
                            hdr["maxLuminance"] = round(50 * 2 ** (data[3] / 32), 1)
                        if len(data) >= 5:
                            hdr["maxFrameAverage"] = round(50 * 2 ** (data[4] / 32), 1)
                        if len(data) >= 6:
                            hdr["minLuminance"] = round(hdr.get("maxLuminance", 0) * (data[5] / 255) ** 2 / 100, 5)
                        info["hdr"] = hdr
                    elif ext == 0 and len(data) >= 2:  # video capability: bit 7 QS (RGB range selectable)
                        info["videoCap"] = {"rgbRangeSelectable": bool(data[1] & 0x40), "ycc": bool(data[1] & 0x80)}
                    blocks.append(f"ext{ext}")
                else:
                    blocks.append({1: "audio", 2: "video", 3: "vendor", 4: "speaker"}.get(tag, f"tag{tag}"))
                p += 1 + ln
            info["dataBlocks"] = blocks
        out["blocks"].append(info)
    return out


def area(poly):
    s = 0.0
    for i in range(len(poly)):
        x1, y1 = poly[i]
        x2, y2 = poly[(i + 1) % len(poly)]
        s += x1 * y2 - x2 * y1
    return abs(s) / 2


def clip(subject, clipper):
    """Sutherland-Hodgman: the part of triangle `subject` inside convex triangle `clipper`."""
    def orient(p, a, b):
        return (b[0] - a[0]) * (p[1] - a[1]) - (b[1] - a[1]) * (p[0] - a[0])

    sign = 1 if orient(clipper[2], clipper[0], clipper[1]) > 0 else -1
    out = list(subject)
    for i in range(3):
        a, b = clipper[i], clipper[(i + 1) % 3]
        inp, out = out, []
        for j in range(len(inp)):
            p, q = inp[j], inp[(j + 1) % len(inp)]
            pin, qin = sign * orient(p, a, b) >= 0, sign * orient(q, a, b) >= 0
            if pin != qin:
                t = orient(p, a, b) / (orient(p, a, b) - orient(q, a, b))
                out.append((p[0] + t * (q[0] - p[0]), p[1] + t * (q[1] - p[1])))
            if qin:
                out.append(q)
        if not out:
            return 0.0
    return area(out)


def coverage(panel, target):
    return clip(list(target), list(panel)) / area(target)


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else "probe.json"
    with open(path, encoding="utf-8-sig") as f:
        mons = json.load(f)
    for m in mons:
        print(f"=== {m['gdi']}  {m['name']}")
        raw = bytes.fromhex(m["edid"])
        e = parse_edid(raw)
        print(f"bounds {m['bounds']}  (DPI-virtualised if the probe is not DPI aware)")
        print(f"interface path {m['path']}")
        if e:
            print(f"EDID {e['version']}: {e['maker']}{e['product']:04X} '{', '.join(e['names'])}' serial {e['serial']} "
                  f"week {e['week']}/{e['year']}  {len(raw)} bytes, {len(e['blocks'])} extension(s)")
            print(f"  size {e['cm'][0]}x{e['cm'][1]} cm, input {e['depth']} bit {'digital' if e['digital'] else 'analog'}, "
                  f"gamma {e['gamma']}, sRGB flag {e['srgbFlag']}, preferred {e.get('preferred')}, ranges {e['ranges']}")
            panel = (e["red"], e["green"], e["blue"])
            print("  EDID xy R %.4f,%.4f  G %.4f,%.4f  B %.4f,%.4f  W %.4f,%.4f" % (*e["red"], *e["green"], *e["blue"], *e["white"]))
            print("  EDID gamut covers: sRGB %.1f%%  P3 %.1f%%  BT.2020 %.1f%%   (area in xy; panel/sRGB = %.2f)" % (
                100 * coverage(panel, SRGB), 100 * coverage(panel, P3), 100 * coverage(panel, BT2020), area(panel) / area(SRGB)))
            for b in e["blocks"]:
                print("  ext:", {k: v for k, v in b.items()})
        else:
            print("no EDID")
        if m["dxgi"]:
            panel = (tuple(m["red"]), tuple(m["green"]), tuple(m["blue"]))
            print(f"DXGI: colour space {m['dxgiColorSpace']} = {DXGI_SPACES.get(m['dxgiColorSpace'], '?')}, {m['dxgiBits']} bit")
            print("  DXGI xy R %.4f,%.4f  G %.4f,%.4f  B %.4f,%.4f  W %.4f,%.4f" % (*m["red"], *m["green"], *m["blue"], *m["white"]))
            print("  DXGI gamut covers: sRGB %.1f%%  P3 %.1f%%  BT.2020 %.1f%%" % (
                100 * coverage(panel, SRGB), 100 * coverage(panel, P3), 100 * coverage(panel, BT2020)))
            print(f"  luminance min {m['minNits']} / max {m['maxNits']} / full-frame {m['maxFullFrameNits']} nits")
        print(f"advanced colour: supported={m['advancedSupported']} enabled={m['advancedEnabled']} "
              f"wideColorEnforced={m['wideColorEnforced']} forceDisabled={m['advancedForceDisabled']} "
              f"bits={m['bitsPerChannel']} encoding={m['colorEncoding']}")
        print(f"mode (24H2+): {m['colorMode']} (0 SDR, 1 auto colour mgmt, 2 HDR)  hdrSupported={m['hdrSupported']} "
              f"hdrUserEnabled={m['hdrUserEnabled']} wideColorUserEnabled={m['wideColorUserEnabled']} "
              f"limitedByPolicy={m['limitedByPolicy']}  SDR white {m['sdrWhiteNits']} nits")
        print(f"ICC (GetICMProfile): {m['icc']}")
        print()
    if winreg:
        print("=== ICM associations (HKCU, read only)")
        base = r"Software\Microsoft\Windows NT\CurrentVersion\ICM\ProfileAssociations\Display"
        try:
            with winreg.OpenKey(winreg.HKEY_CURRENT_USER, base) as k:
                for i in range(winreg.QueryInfoKey(k)[0]):
                    cls = winreg.EnumKey(k, i)
                    with winreg.OpenKey(k, cls) as c:
                        for j in range(winreg.QueryInfoKey(c)[0]):
                            inst = winreg.EnumKey(c, j)
                            with winreg.OpenKey(c, inst) as ik:
                                vals = {}
                                for n in range(winreg.QueryInfoKey(ik)[1]):
                                    name, val, typ = winreg.EnumValue(ik, n)
                                    vals[name] = val if typ != winreg.REG_BINARY else f"<{len(val)} bytes>"
                                print(cls, inst, vals)
        except OSError as ex:
            print("no associations:", ex)


if __name__ == "__main__":
    main()
