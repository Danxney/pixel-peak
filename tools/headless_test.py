#!/usr/bin/env python3
"""Headless test for the Pixel Peak engine.

Loads the *built* libpixelpeak.so via ctypes (the pp_* exports in
cpp/jni.cpp), feeds it the real Kenney atlas pixels, scripts button
inputs and asserts gameplay outcomes. Also renders framebuffer PNGs
(menu, gameplay, plateau, door/win) for visual inspection.

Usage:
    python3 tools/headless_test.py [path/to/libpixelpeak.so]
Default .so path: build/native/lib/arm64-v8a/libpixelpeak.so
Screenshots land in build/headless/.
"""

import ctypes
import os
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SO = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / "build/native/lib/arm64-v8a/libpixelpeak.so"
OUT = ROOT / "build" / "headless"
OUT.mkdir(parents=True, exist_ok=True)

VW, VH = 960, 540
TILE = 36
BTN_LEFT, BTN_RIGHT, BTN_JUMP = 1, 2, 4
MENU, PLAYING, GAMEOVER, WIN = 0, 1, 2, 3
DT = 1.0 / 60.0

failures = []


def check(name, cond, detail=""):
    status = "ok" if cond else "FAIL"
    print(f"[{status}] {name} {detail}")
    if not cond:
        failures.append(name)


def load_lib():
    # libc++ must be loaded first (the .so links against it).
    candidates = [Path(os.environ.get("PREFIX", "")) / "lib/libc++_shared.so",
                  SO.parent / "libc++_shared.so"]
    for cand in candidates:
        if cand.exists():
            try:
                ctypes.CDLL(str(cand), mode=ctypes.RTLD_GLOBAL)
                break
            except OSError:
                continue
    lib = ctypes.CDLL(str(SO), mode=ctypes.RTLD_GLOBAL)
    vp = ctypes.c_void_p
    lib.pp_new.restype = vp
    lib.pp_new.argtypes = []
    for fn, args in [
        ("pp_load_tiles", [vp, ctypes.POINTER(ctypes.c_uint32), ctypes.c_int, ctypes.c_int]),
        ("pp_load_chars", [vp, ctypes.POINTER(ctypes.c_uint32), ctypes.c_int, ctypes.c_int]),
        ("pp_load_bg", [vp, ctypes.POINTER(ctypes.c_uint32), ctypes.c_int, ctypes.c_int]),
        ("pp_buttons", [vp, ctypes.c_int]),
        ("pp_tap", [vp]),
        ("pp_update", [vp, ctypes.c_float]),
        ("pp_render", [vp, ctypes.POINTER(ctypes.c_uint32), ctypes.c_int, ctypes.c_int]),
        ("pp_state", [vp]), ("pp_score", [vp]), ("pp_coins", [vp]),
        ("pp_lives", [vp]), ("pp_sound", [vp]),
        ("pp_teleport", [vp, ctypes.c_float, ctypes.c_float]),
        ("pp_player", [vp, ctypes.POINTER(ctypes.c_float)]),
    ]:
        f = getattr(lib, fn)
        f.argtypes = args
        if fn in ("pp_state", "pp_score", "pp_coins", "pp_lives", "pp_sound"):
            f.restype = ctypes.c_int
    return lib


def atlas_pixels(path):
    from PIL import Image
    im = Image.open(path).convert("RGBA")
    w, h = im.size
    raw = im.tobytes()  # R,G,B,A per pixel
    arr = (ctypes.c_uint32 * (w * h))()
    for i in range(w * h):
        r, g, b, a = raw[i * 4], raw[i * 4 + 1], raw[i * 4 + 2], raw[i * 4 + 3]
        arr[i] = (a << 24) | (r << 16) | (g << 8) | b
    return arr, w, h


def save_frame(lib, g, name):
    from PIL import Image
    buf = (ctypes.c_uint32 * (VW * VH))()
    lib.pp_render(g, buf, VW, VH)
    im = Image.new("RGBA", (VW, VH))
    data = bytearray(VW * VH * 4)
    for i, v in enumerate(buf):
        data[i * 4] = (v >> 16) & 0xFF
        data[i * 4 + 1] = (v >> 8) & 0xFF
        data[i * 4 + 2] = v & 0xFF
        data[i * 4 + 3] = (v >> 24) & 0xFF
    im.frombytes(bytes(data))
    path = OUT / f"{name}.png"
    im.save(path)
    print(f"  screenshot: {path}")


class Sim:
    def __init__(self, lib, g):
        self.lib, self.g = lib, g
        self._pos = (ctypes.c_float * 4)()

    def steps(self, n, buttons=0):
        self.lib.pp_buttons(self.g, buttons)
        for _ in range(n):
            self.lib.pp_update(self.g, DT)

    def pos(self):
        self.lib.pp_player(self.g, self._pos)
        return self._pos[0], self._pos[1], self._pos[2] > 0.5, self._pos[3]

    def teleport(self, tx, ty):
        self.lib.pp_teleport(self.g, tx * TILE, ty * TILE)
        self.steps(2, 0)


def main():
    check("so exists", SO.exists(), str(SO))
    if failures:
        return 1
    lib = load_lib()
    g = lib.pp_new()
    check("game created", bool(g))

    for fn, fname in [("pp_load_tiles", "tiles.png"), ("pp_load_chars", "chars.png"),
                      ("pp_load_bg", "bg.png")]:
        arr, w, h = atlas_pixels(ROOT / "assets" / fname)
        getattr(lib, fn)(g, arr, w, h)
        check(f"loaded {fname}", w > 0 and h > 0, f"{w}x{h}")

    sim = Sim(lib, g)
    # Menu ambient state.
    sim.steps(30, 0)
    check("starts in menu", lib.pp_state(g) == MENU)
    save_frame(lib, g, "menu")

    # Tap to start.
    lib.pp_tap(g)
    sim.steps(30, 0)
    check("tap starts game", lib.pp_state(g) == PLAYING)
    x, y, grounded, _ = sim.pos()
    check("player grounded after start", grounded, f"x={x:.0f} y={y:.0f}")
    ground_y = y
    save_frame(lib, g, "start")

    # Run right through the first coin line.
    sim.steps(150, BTN_RIGHT)
    x2, y2, grounded2, _ = sim.pos()
    check("running right moves player", x2 > x + 150, f"{x:.0f}->{x2:.0f}")
    check("coins collected on ground line", lib.pp_coins(g) >= 2,
          f"coins={lib.pp_coins(g)}")

    # Jump: press and hold, should leave the ground and rise, then land.
    sim.steps(20, 0)
    _, yb, gb, _ = sim.pos()
    lib_events = []
    sim.lib.pp_buttons(g, BTN_JUMP)
    rose = False
    min_y = yb
    for _ in range(50):
        sim.steps(1, BTN_JUMP)
        _, cy, cg, _ = sim.pos()
        min_y = min(min_y, cy)
        if cy < yb - 30:
            rose = True
    check("jump rises", rose and min_y < yb - 60, f"ground={yb:.0f} apex={min_y:.0f}")
    sim.steps(60, 0)
    _, _, landed, _ = sim.pos()
    check("lands again", landed)

    # Fall into the first pit (cols 25-27, teleport above it).
    lives_before = lib.pp_lives(g)
    sim.teleport(26, 8)
    sim.steps(90, 0)
    x3, _, _, _ = sim.pos()
    check("pit fall costs a life", lib.pp_lives(g) == lives_before - 1,
          f"lives {lives_before}->{lib.pp_lives(g)}")
    check("respawns near start", x3 < 10 * TILE, f"x={x3:.0f}")

    # Plateau screenshot (stairs segment around col 50).
    sim.teleport(48, 8)
    sim.steps(40, BTN_RIGHT)
    save_frame(lib, g, "plateau")

    # Checkpoint area screenshot.
    sim.teleport(86, 10)
    sim.steps(40, BTN_RIGHT)
    save_frame(lib, g, "checkpoint")

    # Platform + heart area (segment 7, plank at row 10).
    sim.teleport(125, 7)
    sim.steps(30, 0)
    save_frame(lib, g, "heart_platform")

    # Door: running into it wins the level.
    score_before = lib.pp_score(g)
    sim.teleport(169, 10)
    sim.steps(300, BTN_RIGHT)
    check("reaching door wins", lib.pp_state(g) == WIN,
          f"state={lib.pp_state(g)} score={lib.pp_score(g)}")
    check("win adds life bonus", lib.pp_score(g) > score_before)
    save_frame(lib, g, "win")

    # Sound events were emitted along the way (queue drains cleanly).
    evs = []
    while True:
        e = lib.pp_sound(g)
        if e < 0:
            break
        evs.append(e)
    check("sound events emitted", len(evs) >= 1, f"events={evs[:12]}")

    print()
    if failures:
        print(f"FAILED: {len(failures)} check(s): {failures}")
        return 1
    print("ALL HEADLESS CHECKS PASSED")
    return 0


if __name__ == "__main__":
    sys.exit(main())
