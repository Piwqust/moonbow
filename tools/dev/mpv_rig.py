"""A headless libmpv rig for colour checks: plays a file into a hidden window (nothing appears, no focus
is taken) and reads back what the renderer produced, after colour management.

    from mpv_rig import Rig
    with Rig({"icc-profile": "x.icc"}, monitor=0) as r:
        r.load("bars.mp4")
        w, h, bgr = r.grab()          # window-mode screenshot: the picture as sent to the display
        print(r.get("video-params/colormatrix"), r.get("video-target-params/primaries"))

The DLL is third_party/mpv/libmpv-2.dll. `monitor` is the index in EnumDisplayMonitors order; the window
is placed (hidden) on that monitor, so per-monitor facts (colour space, ICC profile) are that monitor's.
"""
import ctypes
import json
import os
import sys
import time
from ctypes import POINTER, c_char_p, c_double, c_int, c_int64, c_size_t, c_uint64, c_void_p
from typing import Any

HERE = os.path.dirname(os.path.abspath(__file__))
DLL_DIR = os.path.normpath(os.path.join(HERE, "..", "..", "third_party", "mpv"))

MPV_FORMAT_STRING, MPV_FORMAT_FLAG, MPV_FORMAT_INT64, MPV_FORMAT_DOUBLE = 1, 3, 4, 5
MPV_FORMAT_NODE, MPV_FORMAT_NODE_ARRAY, MPV_FORMAT_NODE_MAP, MPV_FORMAT_BYTE_ARRAY = 6, 7, 8, 9
EV_NONE, EV_SHUTDOWN, EV_LOG, EV_END_FILE, EV_FILE_LOADED, EV_PLAYBACK_RESTART = 0, 1, 2, 7, 8, 21


class Node(ctypes.Structure):
    pass


class NodeList(ctypes.Structure):
    _fields_ = [("num", c_int), ("values", POINTER(Node)), ("keys", POINTER(c_char_p))]


class ByteArray(ctypes.Structure):
    _fields_ = [("data", c_void_p), ("size", c_size_t)]


class NodeU(ctypes.Union):
    _fields_ = [("string", c_char_p), ("flag", c_int), ("int64", c_int64), ("dbl", c_double),
                ("list", POINTER(NodeList)), ("ba", POINTER(ByteArray))]


Node._fields_ = [("u", NodeU), ("format", c_int)]


class Event(ctypes.Structure):
    _fields_ = [("event_id", c_int), ("error", c_int), ("reply_userdata", c_uint64), ("data", c_void_p)]


class LogMessage(ctypes.Structure):
    _fields_ = [("prefix", c_char_p), ("level", c_char_p), ("text", c_char_p), ("log_level", c_int)]


def _node_to_py(n) -> Any:
    f = n.format
    if f == MPV_FORMAT_STRING:
        return n.u.string.decode("utf-8", "replace")
    if f == MPV_FORMAT_FLAG:
        return bool(n.u.flag)
    if f == MPV_FORMAT_INT64:
        return n.u.int64
    if f == MPV_FORMAT_DOUBLE:
        return n.u.dbl
    if f == MPV_FORMAT_NODE_ARRAY:
        lst = n.u.list.contents
        return [_node_to_py(lst.values[i]) for i in range(lst.num)]
    if f == MPV_FORMAT_NODE_MAP:
        lst = n.u.list.contents
        return {lst.keys[i].decode(): _node_to_py(lst.values[i]) for i in range(lst.num)}
    if f == MPV_FORMAT_BYTE_ARRAY:
        ba = n.u.ba.contents
        return ctypes.string_at(ba.data, ba.size)
    return None


def monitors(with_names=False):
    """Physical rectangles of every monitor, in EnumDisplayMonitors order; with_names adds "\\\\.\\DISPLAYn"."""
    user32 = ctypes.windll.user32
    out = []
    proc_t = ctypes.WINFUNCTYPE(c_int, c_void_p, c_void_p, POINTER(ctypes.c_long * 4), c_void_p)

    class MonitorInfo(ctypes.Structure):
        _fields_ = [("cbSize", ctypes.c_ulong), ("rcMonitor", ctypes.c_long * 4), ("rcWork", ctypes.c_long * 4),
                    ("dwFlags", ctypes.c_ulong), ("szDevice", ctypes.c_wchar * 32)]

    def cb(mon, _dc, rect, _lp):
        r = rect.contents
        if with_names:
            mi = MonitorInfo()
            mi.cbSize = ctypes.sizeof(mi)
            user32.GetMonitorInfoW(c_void_p(mon), ctypes.byref(mi))
            out.append(((r[0], r[1], r[2], r[3]), mi.szDevice))
        else:
            out.append((r[0], r[1], r[2], r[3]))
        return 1

    user32.EnumDisplayMonitors(None, None, proc_t(cb), None)
    return out


def monitor_index(gdi_name):
    """The index (for Rig(monitor=...)) of the monitor called "\\\\.\\DISPLAY1" and the like."""
    for i, (_rect, name) in enumerate(monitors(True)):
        if name.lower() == gdi_name.lower():
            return i
    raise KeyError(gdi_name)


class Rig:
    def __init__(self, options=None, monitor=0, size=(640, 360), log_level="warn"):
        try:  # physical pixels, so window positions and monitor rectangles agree
            ctypes.windll.user32.SetProcessDpiAwarenessContext(c_void_p(-4))
        except (AttributeError, OSError):
            pass
        os.add_dll_directory(DLL_DIR)
        self.m = ctypes.CDLL(os.path.join(DLL_DIR, "libmpv-2.dll"))
        m = self.m
        m.mpv_create.restype = c_void_p
        m.mpv_set_option_string.argtypes = [c_void_p, c_char_p, c_char_p]
        m.mpv_set_option.argtypes = [c_void_p, c_char_p, c_int, c_void_p]
        m.mpv_set_property_string.argtypes = [c_void_p, c_char_p, c_char_p]
        m.mpv_get_property_string.argtypes = [c_void_p, c_char_p]
        m.mpv_get_property_string.restype = c_void_p
        m.mpv_free.argtypes = [c_void_p]
        m.mpv_initialize.argtypes = [c_void_p]
        m.mpv_command.argtypes = [c_void_p, POINTER(c_char_p)]
        m.mpv_command_node.argtypes = [c_void_p, POINTER(Node), POINTER(Node)]
        m.mpv_free_node_contents.argtypes = [POINTER(Node)]
        m.mpv_wait_event.argtypes = [c_void_p, c_double]
        m.mpv_wait_event.restype = POINTER(Event)
        m.mpv_request_log_messages.argtypes = [c_void_p, c_char_p]
        m.mpv_error_string.restype = c_char_p
        m.mpv_terminate_destroy.argtypes = [c_void_p]
        self.log = []
        self.h = m.mpv_create()
        self.hwnd = self._window(monitor, size)
        wid = c_int64(self.hwnd)
        m.mpv_set_option(self.h, b"wid", MPV_FORMAT_INT64, ctypes.byref(wid))
        base = {"vo": "gpu-next", "ao": "null", "config": "no", "terminal": "no", "osd-level": "0", "idle": "yes",
                "keep-open": "yes", "pause": "yes", "hwdec": "no", "load-scripts": "no", "ytdl": "no",
                "input-default-bindings": "no", "input-vo-keyboard": "no", "cursor-autohide": "no",
                "background-color": "#000000", "audio-display": "no", "sub-auto": "no", "cache": "no"}
        base.update(options or {})
        for k, v in base.items():
            err = m.mpv_set_option_string(self.h, k.encode(), str(v).encode())
            if err < 0:
                raise RuntimeError(f"option {k}={v}: {m.mpv_error_string(err).decode()}")
        err = m.mpv_initialize(self.h)
        if err < 0:
            raise RuntimeError("mpv_initialize: " + m.mpv_error_string(err).decode())
        m.mpv_request_log_messages(self.h, log_level.encode())

    def _window(self, monitor, size):
        user32 = ctypes.windll.user32
        user32.CreateWindowExW.restype = c_void_p
        rects = monitors()
        x, y = (rects[monitor][0], rects[monitor][1]) if monitor < len(rects) else (0, 0)
        # WS_POPUP without WS_VISIBLE: never shown, never takes focus.
        return user32.CreateWindowExW(0x08000000, "Static", "mpv-rig", 0x80000000, x, y, size[0], size[1], None, None,
                                      None, None)

    def close(self):
        if self.h:
            self.m.mpv_terminate_destroy(self.h)
            self.h = None
        if self.hwnd:
            ctypes.windll.user32.DestroyWindow(c_void_p(self.hwnd))
            self.hwnd = None

    def __enter__(self):
        return self

    def __exit__(self, *a):
        self.close()

    # --- properties and commands ---
    def get(self, name):
        p = self.m.mpv_get_property_string(self.h, name.encode())
        if not p:
            return None
        try:
            return ctypes.string_at(p).decode("utf-8", "replace")
        finally:
            self.m.mpv_free(p)

    def get_node(self, name):
        """A structured property (lists, maps) as Python values; None when it is not there."""
        self.m.mpv_get_property.argtypes = [c_void_p, c_char_p, c_int, c_void_p]
        res = Node()
        if self.m.mpv_get_property(self.h, name.encode(), MPV_FORMAT_NODE, ctypes.byref(res)) < 0:
            return None
        try:
            return _node_to_py(res)
        finally:
            self.m.mpv_free_node_contents(ctypes.byref(res))

    def set(self, name, value):
        err = self.m.mpv_set_property_string(self.h, name.encode(), str(value).encode())
        if err < 0:
            raise RuntimeError(f"set {name}={value}: {self.m.mpv_error_string(err).decode()}")

    def cmd(self, *args):
        arr = (c_char_p * (len(args) + 1))(*[str(a).encode() for a in args], None)
        err = self.m.mpv_command(self.h, arr)
        if err < 0:
            raise RuntimeError(f"{args[0]}: {self.m.mpv_error_string(err).decode()}")

    def events(self, timeout=0.1):
        ev = self.m.mpv_wait_event(self.h, timeout).contents
        if ev.event_id == EV_LOG and ev.data:
            lm = ctypes.cast(ev.data, POINTER(LogMessage)).contents
            self.log.append(f"[{lm.prefix.decode()}] {lm.text.decode('utf-8', 'replace').rstrip()}")
        return ev.event_id

    def wait(self, event, timeout=20.0):
        end = time.time() + timeout
        while time.time() < end:
            e = self.events(0.1)
            if e == event:
                return True
            if e == EV_END_FILE and event != EV_END_FILE:
                return False
        return False

    def load(self, path, timeout=20.0):
        self.cmd("loadfile", path, "replace")
        ok = self.wait(EV_PLAYBACK_RESTART, timeout)
        for _ in range(8):  # let the renderer produce a frame
            self.events(0.05)
        return ok

    def seek(self, seconds):
        self.cmd("seek", seconds, "absolute+exact")
        self.wait(EV_PLAYBACK_RESTART, 10)
        for _ in range(8):
            self.events(0.05)

    def grab(self, mode="window"):
        """The current frame as (width, height, bgr0 bytes) from `screenshot-raw <mode>`."""
        args = (Node * 2)()
        for i, s in enumerate((b"screenshot-raw", mode.encode())):
            args[i].format = MPV_FORMAT_STRING
            args[i].u.string = s
        arr = Node()
        arr.format = MPV_FORMAT_NODE_ARRAY
        lst = NodeList(2, ctypes.cast(args, POINTER(Node)), None)
        arr.u.list = ctypes.pointer(lst)
        res = Node()
        err = self.m.mpv_command_node(self.h, ctypes.byref(arr), ctypes.byref(res))
        if err < 0:
            raise RuntimeError("screenshot-raw: " + self.m.mpv_error_string(err).decode())
        try:
            d = _node_to_py(res)
        finally:
            self.m.mpv_free_node_contents(ctypes.byref(res))
        return d["w"], d["h"], d["data"], d["stride"], d["format"]

    def log_text(self):
        return "\n".join(self.log)


def pixel(shot, x, y):
    """(r, g, b) at x, y of a grab() result (bgr0 / bgra)."""
    w, h, data, stride, fmt = shot
    o = y * stride + x * 4
    return data[o + 2], data[o + 1], data[o]


if __name__ == "__main__":
    path = sys.argv[1]
    with Rig() as r:
        r.load(path)
        shot = r.grab()
        print("window", shot[0], "x", shot[1], "format", shot[4], "centre", pixel(shot, shot[0] // 2, shot[1] // 2))
        for k in ("video-params", "video-target-params", "video-out-params"):
            print(k, r.get(k))
        print(r.log_text())
