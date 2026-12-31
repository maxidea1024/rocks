"""Lays the thirteen cuts of the glide over the finished ground and writes their control points to SkyCarrierGlidePath.h
(Docs/Design/SkyCarrierGlideJourney.ko.md). A route is given by a few places on the map; it is smoothed until the lifter need not lie on
its wing, flown at an even speed, and fitted with the control points of a cubic B-spline, one every two seconds.

    python valley_flight.py           # writes the header when every clearance holds
    python valley_flight.py --check   # only measures

After a change of the header: clang-format it, then plant again (valley_plants.py keeps the flight clear).
"""
import argparse

import numpy as np
from scipy.interpolate import splev, splprep
from scipy.ndimage import gaussian_filter1d, maximum_filter, maximum_filter1d

import valley_glide
import valley_ground
import valley_preview
from valley_glide import KNOT_SECONDS, Cut

STEP = .1                                               # seconds between the samples a route is fitted to


def knots_for(seconds):
    return int(np.ceil(seconds / KNOT_SECONDS)) + 3


def fit(places, seconds):
    """The control points whose curve passes these places, one every STEP."""
    n = knots_for(seconds); t = np.arange(len(places)) * STEP / KNOT_SECONDS; i = np.minimum(t.astype(int), n - 4); u = t - i; v = 1 - u; basis = np.zeros((len(t), n)); row = np.arange(len(t))
    for k, part in enumerate((v**3, 3 * u**3 - 6 * u**2 + 4, 3 * v**3 - 6 * v**2 + 4, u**3)):
        basis[row, i + k] = part / 6
    even = np.diff(np.eye(n), 3, axis=0) * .02 * len(t)**.5; ends = np.diff(np.eye(n), 2, axis=0)[[0, -1]] * .02          # keeps the outer points from running off
    return np.linalg.lstsq(np.vstack((basis, even, ends)), np.vstack((places, np.zeros((len(even) + 2, 3)))), rcond=None)[0]


def keys(rows, seconds):
    """Control points from rows of (share of the cut, x, y, z)."""
    at = (np.arange(knots_for(seconds)) - 1) * KNOT_SECONDS / seconds; rows = np.array(rows, float); return np.stack([np.interp(at, rows[:, 0], rows[:, k]) for k in (1, 2, 3)], 1)


class Designer:
    def __init__(self, height, cell, roads):
        self.top = np.maximum(maximum_filter(height, 9), valley_preview.WATER).astype(np.float32); self.cell, self.roads, self.cuts = cell, roads, []

    def cut(self, name, seconds, fov, lifter, camera, aim, stands=False):
        self.cuts.append(Cut(name, np.round(lifter, 1), np.round(keys(camera, seconds), 1), np.round(keys(aim, seconds), 1), float(seconds), float(fov), stands))

    def route(self, seconds, places, speed, over=None, height=None, smooth=0.):
        """speed: metres a second at the start and the end. Either over: metres above the ground at the start and the end, or height: rows of (share, metres)."""
        curve, _ = splprep(np.array(places, float).T, s=len(places) * smooth**2, k=3); fine = np.array(splev(np.linspace(0, 1, 4000), curve)).T; long = np.append(0, np.cumsum(np.hypot(*np.diff(fine, axis=0).T)))
        t = np.arange(0, KNOT_SECONDS * np.ceil(seconds / KNOT_SECONDS) + STEP / 2, STEP); way = speed[0] * t + (speed[1] - speed[0]) * t**2 / (2 * seconds); assert way[-1] < long[-1] + 60, f"the route is {long[-1]:.0f} m, the flight {way[-1]:.0f} m"
        xy = np.stack([np.interp(way, long, fine[:, k]) for k in (0, 1)], 1)
        if over is None:
            z = np.interp(t / t[-1], *np.array(height, float).T)
        else:                                               # rises before the ground does
            ground = np.array([valley_preview.at(self.top, *(p / self.cell)) for p in xy]); z = gaussian_filter1d(maximum_filter1d(ground, 15, mode="nearest"), 14, mode="nearest") + np.linspace(*over, len(t))
        return fit(np.column_stack((xy, z)), seconds)

    def roadside(self, seconds, meet=700, speed=118., pass_at=3.6):
        """The lifter comes from behind and passes low over a camera beside the road; the road leads on towards the sun."""
        line = self.roads["Lake"]; i = meet // 2; ahead = line[i + 30] - line[i - 30]; ahead[2] = 0; ahead /= np.linalg.norm(ahead); side = np.array((-ahead[1], ahead[0], 0)); t = np.arange(0, seconds + STEP / 2, STEP)[:, None] - pass_at
        eye = line[i] - side * 9 + np.array((0, 0, 1.6)); places = line[i] + side * 4 + ahead * speed * t + np.array((0, 0, 1.)) * (22 + .35 * t**2); far = [line[i + n] + np.array((0, 0, z)) for n, z in ((90, 8), (100, 26))]
        return fit(places, seconds), [(0, *eye), (1, *eye)], [(0, *far[0]), (1, *far[1])]


def design(d):
    line = lambda text: [tuple(float(v) for v in row.split()) for row in text.split(",")]
    d.cut("Cloud", 9, 74, np.array(line("840 2960 1350, 1070 2990 1275, 1300 3020 1185, 1530 3050 1085, 1765 3085 985, 2005 3120 895, 2245 3155 815, 2485 3185 750")), [(0, -30, -9, 7), (.5, -34, -3, 8), (1, -38, 12, 9.5)], [(0, 60, 2, -8), (1, 60, 2, -10)])
    d.cut("River", 17, 68, d.route(17, line("1150 3480, 1450 3680, 1800 3740, 2130 3610, 2450 3350, 2800 3110, 3200 2990, 3600 3040, 3900 3180"), (106, 106), height=[(0, 48), (.25, 38), (1, 35)], smooth=36),
          [(0, -58, 14, 5), (.35, -56, 4, 4), (.7, -52, -10, 4), (1, -46, -18, 5)], [(0, 60, -6, -6), (1, 70, -10, -6)])
    lifter, eye, aim = d.roadside(8); d.cut("Roadside", 8, 62, lifter, eye, aim, stands=True)
    d.cut("Lake", 13, 66, d.route(13, line("3860 3040, 4100 3340, 4370 3690, 4640 4030, 4960 4440"), (118, 118), height=[(0, 36), (.3, 29), (1, 28)]), [(0, -62, -14, 3.5), (.5, -60, -4, 2.5), (1, -58, 8, 3)], [(0, 60, 14, 1), (1, 60, 12, 3)])
    d.cut("Hollow", 14, 66, d.route(14, line("3330 3260, 3480 3090, 3620 2900, 3740 2680, 3815 2450, 3865 2220, 3870 2000, 3860 1800"), (98, 92), over=(22, 24), smooth=10), [(0, -50, 10, 7), (.4, -48, -6, 7), (1, -46, -14, 9)], [(0, 60, 0, -6), (1, 60, 4, -2)])
    d.cut("Hairpins", 14, 64, d.route(14, line("3700 2900, 3770 2600, 3850 2300, 3900 2000, 3900 1700, 3870 1400, 3850 1100"), (100, 100), height=[(0, 150), (.35, 215), (.7, 330), (1, 372)], smooth=10),
          [(0, -46, 26, 12), (.5, -44, 12, 14), (1, -46, -10, 15)], [(0, 60, -16, -4), (.6, 60, -6, -16), (1, 60, 0, -22)])
    d.cut("Over", 15, 70, d.route(15, line("3560 130, 3660 420, 3800 740, 3960 1060, 4100 1400, 4240 1760, 4400 2100"), (112, 112), over=(44, 64), smooth=10), [(0, -54, 12, 5), (.5, -52, 0, 6), (1, -50, -8, 7)], [(0, 60, 10, 9), (.5, 60, 8, 8), (1, 60, 12, 3)])
    d.cut("Ridge", 11, 62, np.array(line("3180 2640 330, 3420 2590 318, 3660 2540 312, 3900 2500 318, 4135 2490 330, 4372 2515 332, 4600 2580 325, 4822 2675 315, 5035 2795 300")), [(0, -22, 26, -1), (.4, -8, 31, 1.5), (.75, 12, 30, 4), (1, 30, 21, 4.5)], [(0, 6, -8, 0), (1, 6, -8, 0)])
    d.cut("Shafts", 24, 66, d.route(24, line("4930 4180, 5010 4480, 5090 4800, 5120 5120, 5080 5450, 5060 5780, 5140 6100, 5260 6420, 5400 6720"), (92, 88), over=(20, 26), smooth=14),
          [(0, -56, 10, 3), (.3, -52, -4, 3), (.65, -50, 6, 3), (1, -52, 12, 4)], [(0, 60, -14, 7), (.5, 60, -14, 9), (1, 60, -6, 10)])
    d.cut("Wide", 14, 72, d.route(14, line("2650 3880, 3050 3840, 3500 3760, 4000 3640, 4400 3500, 4800 3300"), (122, 122), height=[(0, 400), (.5, 500), (1, 560)]), [(0, -46, -20, 18), (1, -52, 16, 20)], [(0, 60, 6, -24), (1, 60, -6, -30)])
    d.cut("Bends", 17, 68, d.route(17, line("5000 4290, 5330 4290, 5640 4130, 5860 3910, 6120 3740, 6420 3690, 6720 3790, 6960 4020, 7200 4290, 7500 4600"), (106, 106), height=[(0, 38), (1, 36)], smooth=36),
          [(0, -58, -14, 5), (.5, -54, 6, 4), (1, -48, 16, 5)], [(0, 60, 6, -6), (1, 70, 8, -6)])
    d.cut("Climb", 9, 70, np.array(line("5030 4080 455, 5260 4040 490, 5490 4000 575, 5705 3955 720, 5895 3905 905, 6070 3850 1110, 6235 3790 1330, 6400 3725 1560")), [(0, 33, 10, 9), (.5, 33, 2, 5), (1, 33, -7, 3)], [(0, -16, 0, -1), (1, -16, 0, -1)])
    d.cut("Canyon", 15, 66, d.route(15, line("6000 3500, 6500 3650, 7000 3820, 7500 4000, 8000 4210, 8300 4350"), (130, 130), height=[(0, 1560), (.5, 1600), (1, 1720)]), [(0, -52, 12, 6), (.5, -48, 0, 5), (1, -44, -12, 6)], [(0, 60, 8, -3), (1, 60, 2, 2)])


def tables(cuts):
    point = lambda p: "{" + ", ".join(f"{v + 0.:.1f}" for v in p) + "}"; out = []
    for c in cuts:
        out.append(f"inline constexpr SkyCarrierGlideKnot SkyCarrierGlide{c.name}[] = {{\n" + ",\n".join("{" + ", ".join(map(point, row)) + "}" for row in zip(c.lifter, c.camera, c.aim)) + "};\n")
    rows = ",\n".join(f"{{SkyCarrierGlide{c.name}, {c.seconds:.1f}, {c.fov:.1f}, SkyCarrierGlideFrame::{'Ground' if c.stands else 'Lifter'}}}" for c in cuts)
    return "".join(out) + f"\ninline constexpr SkyCarrierGlideCut SkyCarrierGlideCuts[] = {{\n{rows}}};\n"


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter); parser.add_argument("--check", action="store_true"); args = parser.parse_args()
    height, _, cell, _ = valley_ground.read_ground(valley_glide.GROUND); designer = Designer(height, cell, np.load(valley_glide.GROUND.parent / "roads.npz")); design(designer)
    good = valley_glide.check(valley_glide.Flight(designer.cuts), height.astype(np.float32), cell)
    if good and not args.check:
        text = valley_glide.HEADER.read_text(encoding="utf-8"); begin, end = "// <flight>\n", "// </flight>\n"; head, rest = text.split(begin); tail = rest.split(end)[1]
        valley_glide.HEADER.write_text(head + begin + tables(designer.cuts) + end + tail, encoding="utf-8", newline="\n"); print("wrote", valley_glide.HEADER.name)
    raise SystemExit(0 if good else 1)
