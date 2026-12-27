"""Flight path through the lit tunnel of the sky carrier demo (Docs/Design/SkyCarrierDemo.ko.md "터널").

The path is laid out as heading and climb over time and stored as knots of a cubic B-spline, one per second, in the axes
of the engine (metres from the ship, +X bow, +Y starboard, +Z up). The scene flies it and stands the tunnel round it, the
cloud material keeps its small clouds off it, so both read it from here. Lights pass on the beats of the music.

Usage:   python tunnel_path.py     (writes Programs/Sandbox/Private/SkyCarrierTunnelPath.h; ROCKS_CLANG_FORMAT names the
                                    project's clang-format)
"""
import math
import os
import pathlib
import subprocess

import numpy as np

BEAT = 60 / 166                                         # seconds; four beats to the bar
SECONDS = 128 * BEAT                                    # 32 bars, so the music repeats the 16 bars before the rings twice without a seam
PHASE = 162 / (4 * BEAT) % 1 * 4 * BEAT                 # the flight starts this long after a bar of the music
SPEED = 270.0                                           # metres per second inside the tubes
CRUISE, BURN = 140.0, (3.3, 5.9)                        # the flight arrives at this speed and lights the burners between these seconds
# Tubes: first and last bar of the music, counted from the start. Open sky between them.
TUBES = ((3.5, 12), (13.5, 22), (23.5, 30.5))
# Stretches of open lattice instead of walls, in bars. The sun flickers through.
OPEN = ((17, 18), (27.5, 30.5))
STATIONS_PER_BEAT = 4                                   # one tunnel module per quarter beat
# Small clouds stand round the flight inside this square (its corner and size in metres), away from the ship.
CLOUDS_CORNER, CLOUDS_SIZE, CLOUDS_PIXELS = (-7800.0, -10900.0), 12000.0, 1024
CLOUDS_REACH = 1500.0                                   # and no further from the flight than this
END = (-420.0, -900.0, 170.0)                          # leaves towards the ship with the sun beside it
# time (s), heading (deg, + turns to starboard), climb (deg). The sun stands at heading 52, 17 deg high.
COURSE = ((-3, 20, 0), (2.4, 20, 0), (7.0, -26, -6), (12.0, 32, 7), (17.2, 86, -5), (18.8, 86, 0), (23.8, 134, 6), (29.4, 70, -7),
          (32.2, 44, 0), (33.6, 44, 2), (38.4, 94, 6), (42.8, 56, -3), (44.6, 62, 0), (50, 62, 0))


def bar(n):
    """Time of a bar of the music after the start of the flight."""
    return n * 4 * BEAT - PHASE


def _course(t):
    """Smooth heading and climb: cubic pieces that are level at every key."""
    keys = np.array(COURSE)
    i = np.clip(np.searchsorted(keys[:, 0], t, side="right") - 1, 0, len(keys) - 2)
    a, b = keys[i], keys[i + 1]
    u = np.clip((t - a[..., 0]) / (b[..., 0] - a[..., 0]), 0, 1)
    u = u * u * (3 - 2 * u)
    return np.radians(a[..., 1] + (b[..., 1] - a[..., 1]) * u), np.radians(a[..., 2] + (b[..., 2] - a[..., 2]) * u)


def _speed(t):
    u = np.clip((t - BURN[0]) / (BURN[1] - BURN[0]), 0, 1)
    return CRUISE + (SPEED - CRUISE) * u * u * (3 - 2 * u)


def knots():
    """Control points; knot i pulls the path at i - 1 seconds."""
    n = math.ceil(SECONDS) + 1
    step = 1 / 200
    t = np.arange(-1, n + 1, step)
    heading, climb = _course(t)
    way = np.stack([np.cos(heading) * np.cos(climb), np.sin(heading) * np.cos(climb), np.sin(climb)], -1) * _speed(t)[:, None] * step
    at = np.cumsum(way, 0) - way
    at += np.array(END) - at[round((SECONDS + 1) / step)]
    through = at[::200][:n + 2]                         # the path at whole seconds from -1
    m = len(through)
    system = np.eye(m) * 4 / 6 + (np.eye(m, k=1) + np.eye(m, k=-1)) / 6
    system[0, :2] = system[-1, -2:] = 0
    system[0, 0] = system[-1, -1] = 1
    return np.round(np.linalg.solve(system, through), 1)


def sample(t, points=None):
    """Position, velocity and acceleration at the times t."""
    k = knots() if points is None else points
    t = np.clip(np.atleast_1d(np.asarray(t, float)), 0, len(k) - 3)
    i = np.minimum(t.astype(int), len(k) - 4)
    u = (t - i)[:, None]; v = 1 - u
    p = [k[i + j] for j in range(4)]
    weigh = lambda *w: sum(a * b for a, b in zip(w, p))
    return (weigh(v ** 3 / 6, (3 * u ** 3 - 6 * u ** 2 + 4) / 6, (3 * v ** 3 - 6 * v ** 2 + 4) / 6, u ** 3 / 6),
            weigh(-v * v / 2, 1.5 * u * u - 2 * u, 2 * v - 1.5 * v * v, u * u / 2), weigh(v, 3 * u - 2, 3 * v - 2, u))


def in_tube(t):
    return any(bar(a) <= t <= bar(b) for a, b in TUBES)


def cloud_mask():
    """Where the small clouds may stand (0..1), rows along +Y: not in the tubes, not on the flight, not at the ship."""
    axis = (np.arange(CLOUDS_PIXELS) + .5) / CLOUDS_PIXELS * CLOUDS_SIZE
    x, y = np.meshgrid(axis + CLOUDS_CORNER[0], axis + CLOUDS_CORNER[1])
    t = np.arange(-2, SECONDS + 1, .05)
    near = np.full(x.shape, 1e9)
    for p, time in zip(sample(t)[0], t):
        near = np.minimum(near, np.hypot(x - p[0], y - p[1]) - (8 if in_tube(time) else 0))
    ramp = lambda v, lo, hi: (lambda u: u * u * (3 - 2 * u))(np.clip((v - lo) / (hi - lo), 0, 1))
    edge = np.minimum(np.minimum(x - CLOUDS_CORNER[0], CLOUDS_CORNER[0] + CLOUDS_SIZE - x), np.minimum(y - CLOUDS_CORNER[1], CLOUDS_CORNER[1] + CLOUDS_SIZE - y))
    return ramp(near, 38, 120) * (1 - ramp(near, CLOUDS_REACH * .7, CLOUDS_REACH)) * ramp(np.hypot(x, y), 700, 1100) * ramp(edge, 60, 700)


def spans(bars):
    return ", ".join("{%d, %d}" % (a * 4 * STATIONS_PER_BEAT, b * 4 * STATIONS_PER_BEAT) for a, b in bars)


def header():
    looks = ("Amber", "White", "Red")
    lines = ["#pragma once", "", '#include "SkyCarrierSpline.h"', "", "// Generated by SkyCarrierContent/Sources/tunnel_path.py. Do not edit.", "", "namespace sandbox {", "",
             "// One second between the knots.", "inline constexpr double SkyCarrierTunnelKnotSeconds = 1.0;",
             "inline constexpr SkyCarrierKnot SkyCarrierTunnelPath[] = {", ",\n".join("{%.1f, %.1f, %.1f}" % tuple(k + 0.0) for k in knots()) + "};", "",
             "// A tube: first and last quarter beat after the first bar line of the flight, and the bar line itself (seconds).",
             f"inline constexpr double SkyCarrierTunnelFirstBar = {bar(0):.9f};",
             "struct SkyCarrierTube { int first; int last; };",
             "inline constexpr SkyCarrierTube SkyCarrierTubes[] = {" + spans(TUBES) + "};",
             "// Where a tube is a lattice instead of walls.", "inline constexpr SkyCarrierTube SkyCarrierOpenTubes[] = {" + spans(OPEN) + "};", "",
             "// Speed in the tubes (cm/s) and the seconds in which the flight gathers it.", f"inline constexpr double SkyCarrierTunnelSpeed = {SPEED * 100:.1f};",
             f"inline constexpr double SkyCarrierTunnelBurnStart = {BURN[0]:.1f};", f"inline constexpr double SkyCarrierTunnelBurnEnd = {BURN[1]:.1f};", "",
             "} // namespace sandbox", ""]
    out = pathlib.Path(__file__).resolve().parents[2] / "Private/SkyCarrierTunnelPath.h"
    out.write_text("\n".join(lines), encoding="utf-8", newline="\n")
    subprocess.run([os.environ["ROCKS_CLANG_FORMAT"], "-i", str(out)], check=True)


if __name__ == "__main__":                              # the header, and what the numbers above lead to
    header()
    t = np.arange(0, SECONDS, 1 / 60)
    p, v, a = sample(t)
    speed = np.linalg.norm(v, axis=1)
    curve = np.linalg.norm(np.cross(v, a), axis=1) / speed ** 3
    load = np.linalg.norm(a - (a * v).sum(1)[:, None] * v / speed[:, None] ** 2 + np.array((0, 0, 9.8)), axis=1) / 9.8
    print(f"speed {speed.min():.0f}-{speed.max():.0f} m/s, tightest radius {1 / curve.max():.0f} m, load {load.max():.1f} g, height {p[:, 2].min():.0f}..{p[:, 2].max():.0f} m, "
          f"nearest to the ship {np.linalg.norm(p, axis=1).min():.0f} m, length {speed.sum() / 60:.0f} m")
    for a0, b0 in TUBES:
        print(f"tube {bar(a0):.2f}-{bar(b0):.2f} s")
    apart = np.linalg.norm(p[:, None] - p[None], axis=-1); far = np.abs(t[:, None] - t[None]) > 1.5
    print(f"parts of the path come within {apart[far].min():.0f} m of each other")
    print(f"box {np.round(p.min(0))} .. {np.round(p.max(0))}")
    for s in (0, 5, 12, 17, 19, 24, 32, 34, 40, 46):
        q, w, _ = (x[0] for x in sample(s))
        print(f"{s:5.1f} s at {np.round(q)}, heading {math.degrees(math.atan2(w[1], w[0])):.0f}, climb {math.degrees(math.asin(w[2] / np.linalg.norm(w))):.0f}")
