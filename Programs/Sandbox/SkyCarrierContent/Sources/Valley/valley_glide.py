"""The flight of the glide, read from SkyCarrierGlidePath.h, so that the demo and the planting never disagree.

    python valley_glide.py                                     # clearances, speeds and banks; fails when something comes too close
    python valley_glide.py --sheet <folder> [--only name,...]  # five moments of every cut over the bare land (a sketch, not the engine)
"""
import argparse
import pathlib
import re
import typing

import numpy as np
from scipy.ndimage import maximum_filter

import valley_ground
import valley_preview

HERE = pathlib.Path(__file__).resolve().parent
HEADER = HERE.parents[2] / "Private" / "SkyCarrierGlidePath.h"
GROUND = HERE.parent / "Export" / "Valley" / "valley.ground"
KNOT_SECONDS, GRAVITY = 2.0, 9.8
BANK_WEIGHT = 1.25                                      # as in SkyCarrierGlide.cpp
WING, EYE, STANDING_EYE = 10.0, 4.0, 1.4                # metres over the ground: under a wing, under a camera that flies and one that stands
SLOWEST, FASTEST, STEEPEST = 85.0, 142.0, 60.0          # metres a second, degrees of bank


class Cut(typing.NamedTuple):
    name: str
    lifter: np.ndarray                                  # control points: metres in the valley
    camera: np.ndarray                                  # metres in the valley when it stands, else ahead, right and up of the lifter
    aim: np.ndarray                                     # the point looked at, in the same frame as the camera
    seconds: float
    fov: float
    stands: bool


def along(knots, seconds):
    """Place, speed and acceleration, as SkyCarrierAlong."""
    scaled = np.clip(seconds / KNOT_SECONDS, 0, len(knots) - 3); i = min(int(scaled), len(knots) - 4); u = scaled - i; v = 1 - u; k = knots[i:i + 4]
    weight = np.array((v**3, 3 * u**3 - 6 * u**2 + 4, 3 * v**3 - 6 * v**2 + 4, u**3)) / 6; rate = np.array((-.5 * v * v, 1.5 * u * u - 2 * u, 2 * v - 1.5 * v * v, .5 * u * u)) / KNOT_SECONDS
    return weight @ k, rate @ k, np.array((v, 3 * u - 2, 3 * v - 2, u)) / KNOT_SECONDS**2 @ k


def read(text):
    """The cuts in the order of SkyCarrierGlideCuts."""
    cuts = []; rows = re.search(r"SkyCarrierGlideCuts\[\] = \{(.*?)\};", text, re.S).group(1)
    for name, seconds, fov, frame in re.findall(r"\{SkyCarrierGlide(\w+),\s*([\d.]+),\s*([\d.]+),\s*SkyCarrierGlideFrame::(\w+)\}", rows):
        body = re.search(rf"SkyCarrierGlide{name}\[\] = \{{(.*?)\}};", text, re.S).group(1); knots = np.array([float(v) for v in re.findall(r"-?\d+\.\d+", body)]).reshape(-1, 3, 3)
        assert (len(knots) - 3) * KNOT_SECONDS >= float(seconds), f"{name}: too few knots"; cuts.append(Cut(name, *knots.transpose(1, 0, 2), float(seconds), float(fov), frame == "Ground"))
    assert len(cuts) == rows.count("SkyCarrierGlideFrame::"), "a row of SkyCarrierGlideCuts was not understood"; return cuts


class Moment(typing.NamedTuple):
    lifter: np.ndarray
    speed: np.ndarray
    push: np.ndarray
    eye: np.ndarray
    aim: np.ndarray


class Flight:
    def __init__(self, cuts=None):
        self.cuts = read(HEADER.read_text(encoding="utf-8")) if cuts is None else cuts

    def named(self, name):
        return next(c for c in self.cuts if c.name == name)

    @staticmethod
    def at(cut, seconds):
        where, speed, push = along(cut.lifter, seconds); eye, aim = (along(k, seconds)[0] for k in (cut.camera, cut.aim))
        if not cut.stands:
            ahead = np.array((speed[0], speed[1], 0.)) / np.hypot(*speed[:2]); right = np.array((-ahead[1], ahead[0], 0.)); eye, aim = (where + ahead * o[0] + right * o[1] + np.array((0, 0, o[2])) for o in (eye, aim))
        return Moment(where, speed, push, eye, aim)

    def moments(self, cut, step=.1):
        return [self.at(cut, t) for t in np.arange(0, cut.seconds, step)]


def check(flight, height, cell):
    """The ground is the highest within a cell, so a slope beside the wing counts."""
    top = np.maximum(maximum_filter(height, 5), valley_preview.WATER); good = True; angle = lambda a, b: np.degrees(np.arccos(np.clip(a @ b / np.linalg.norm(a) / np.linalg.norm(b), -1, 1)))
    over = lambda field, p: p[2] - max(valley_preview.at(field, p[0] / cell, p[1] / cell), valley_preview.WATER)
    for cut in flight.cuts:
        s = flight.moments(cut); speed = np.array([np.linalg.norm(m.speed) for m in s]); near = min(over(top, m.lifter) for m in s); eye = min(over(height, m.eye) for m in s)
        bank = max(np.degrees(np.arctan2(abs(m.speed[0] * m.push[1] - m.speed[1] * m.push[0]) / np.hypot(*m.speed[:2]), BANK_WEIGHT * GRAVITY)) for m in s); sun = min(angle(m.aim - m.eye, valley_preview.SUN) for m in s)
        ok = near > WING and eye > (STANDING_EYE if cut.stands else EYE) and speed.min() > SLOWEST and speed.max() < FASTEST and bank < STEEPEST; good &= ok
        print(f"{cut.name:9s} {cut.seconds:5.1f} s  {speed.min():5.1f}..{speed.max():5.1f} m/s  bank {bank:3.0f}  lifter {near:7.1f} m, camera {eye:7.1f} m over the ground  sun {sun:3.0f} degrees from the view  {'ok' if ok else 'BAD'}")
    print(f"{sum(c.seconds for c in flight.cuts):g} s"); return good


def sheet(flight, height, weights, cell, folder, only=()):
    from PIL import Image, ImageDraw
    folder = pathlib.Path(folder); folder.mkdir(parents=True, exist_ok=True); color = valley_preview.shade(height, weights, cell); color[height < valley_preview.WATER] = (.04, .10, .16); size = (576, 324)
    for cut in (c for c in flight.cuts if not only or c.name in only):
        row = []
        for share in (.03, .27, .5, .74, .97):
            m = flight.at(cut, share * cut.seconds); rgb = valley_preview.picture(height, color, cell, m.eye, m.aim, cut.fov, size); image = Image.fromarray((np.clip(rgb * 1.5, 0, 1)**(1 / 2.2) * 255).astype(np.uint8)); draw = ImageDraw.Draw(image)
            f = m.aim - m.eye; f /= np.linalg.norm(f); r = np.array((-f[1], f[0], 0)); r /= np.linalg.norm(r); u = np.cross(f, r); k = size[0] / 2 / np.tan(np.radians(cut.fov / 2))
            spot = lambda p: (size[0] / 2 + (p - m.eye) @ r / max((p - m.eye) @ f, 1) * k, size[1] / 2 - (p - m.eye) @ u / max((p - m.eye) @ f, 1) * k)
            ahead = np.array((m.speed[0], m.speed[1], 0)) / np.hypot(*m.speed[:2]); side = np.array((-ahead[1], ahead[0], 0)); nose = m.speed / np.linalg.norm(m.speed)
            if (m.lifter - m.eye) @ f > 1:
                draw.line([spot(m.lifter + side * 11), spot(m.lifter - side * 11)], fill=(255, 60, 40), width=2); draw.line([spot(m.lifter + nose * 9), spot(m.lifter - nose * 9)], fill=(255, 220, 40), width=2)
            if valley_preview.SUN @ f > .1:
                x, y = spot(m.eye + valley_preview.SUN * 1e5); draw.ellipse((x - 9, y - 9, x + 9, y + 9), fill=(255, 250, 200))
            draw.text((4, 4), f"{cut.name} {share * cut.seconds:.1f}s", fill=(255, 255, 255)); row.append(np.asarray(image))
        Image.fromarray(np.concatenate(row, 1)).save(folder / f"{cut.name}.png")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter); parser.add_argument("--sheet"); parser.add_argument("--only", default=""); args = parser.parse_args()
    flight = Flight(); height, weights, cell, _ = valley_ground.read_ground(GROUND); height = height.astype(np.float32); good = check(flight, height, cell)
    if args.sheet:
        sheet(flight, height, weights, cell, args.sheet, [n for n in args.only.split(",") if n])
    raise SystemExit(0 if good else 1)
