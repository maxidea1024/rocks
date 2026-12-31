"""The flight of the glide, read from SkyCarrierGlidePath.h, so that the demo and the planting never disagree.

    python valley_glide.py                      # clearances and speeds; fails when the camera or the lifter comes too close
    python valley_glide.py --sheet <file>       # five moments of every cut over the bare land (a sketch, not the engine)
"""
import argparse
import pathlib
import re

import numpy as np

import valley_preview

HEADER = pathlib.Path(__file__).resolve().parents[3] / "Private" / "SkyCarrierGlidePath.h"
CUTS = ("Cloud", "Ridge", "Shore", "Lake", "Climb")
KNOT_SECONDS = 2.0


def table(text, name):
    body = re.search(rf"{name}\[\] = \{{(.*?)\}};", text, re.S).group(1); rows = re.findall(r"\{([^{}]*)\}", body)
    return np.array([[float(v) for v in row.split(",")] for row in rows]) if rows else np.array([float(v) for v in body.split(",")])


class Flight:
    def __init__(self):
        text = HEADER.read_text(encoding="utf-8"); self.path = [table(text, f"SkyCarrierGlide{c}Path") for c in CUTS]; self.camera = [table(text, f"SkyCarrierGlide{c}Camera") for c in CUTS]
        self.aims, self.starts, self.fov = table(text, "SkyCarrierGlideAims"), table(text, "SkyCarrierGlideCutBars"), table(text, "SkyCarrierGlideFieldsOfView")
        self.bar = 240 / 166; self.ends = np.append(self.starts[1:], float(re.search(r"SkyCarrierGlideBars = ([\d.]+)", text).group(1)))
        for cut in range(5):
            assert len(self.path[cut]) == len(self.camera[cut]) and (len(self.path[cut]) - 3) * KNOT_SECONDS >= self.seconds(cut), f"{CUTS[cut]}: too few knots"

    def seconds(self, cut):
        return (self.ends[cut] - self.starts[cut]) * self.bar

    @staticmethod
    def along(knots, seconds):
        scaled = np.clip(seconds / KNOT_SECONDS, 0, len(knots) - 3); i = min(int(scaled), len(knots) - 4); u = scaled - i; v = 1 - u; k = knots[i:i + 4]
        weight = np.array((v**3, 3 * u**3 - 6 * u**2 + 4, 3 * v**3 - 6 * v**2 + 4, u**3)) / 6; rate = np.array((-.5 * v * v, 1.5 * u * u - 2 * u, 2 * v - 1.5 * v * v, .5 * u * u)) / KNOT_SECONDS
        return weight @ k, rate @ k

    def at(self, cut, seconds):
        """Lifter, its velocity, camera, the point looked at."""
        where, speed = self.along(self.path[cut], seconds); ahead = np.array((speed[0], speed[1], 0.)) / np.hypot(*speed[:2]); right = np.array((-ahead[1], ahead[0], 0.))
        turn = lambda o: ahead * o[0] + right * o[1] + np.array((0, 0, o[2])); camera = self.along(self.camera[cut], seconds)[0]
        return where, speed, camera if CUTS[cut] == "Shore" else where + turn(camera), where + turn(self.aims[cut])


def check(flight, height, cell):
    ground = lambda p: max(valley_preview.at(height, p[0] / cell, p[1] / cell), valley_preview.WATER); good = True
    for cut, name in enumerate(CUTS):
        steps = np.arange(0, flight.seconds(cut), .1); s = [flight.at(cut, t) for t in steps]; speed = np.array([np.linalg.norm(x[1]) for x in s])
        near = min(min(x[0][2] - ground(x[0] + (dx, dy, 0)) for dx in (-14, 0, 14) for dy in (-14, 0, 14)) for x in s); view = min(x[2][2] - ground(x[2]) for x in s)
        ok = near > (12 if name in ("Shore", "Lake") else 25) and view > {"Shore": .3, "Lake": 12}.get(name, 25) and speed.min() > 95 and speed.max() < 165; good &= ok
        print(f"{name:7s} {flight.seconds(cut):5.2f} s  speed {speed.min():5.1f}..{speed.max():5.1f} m/s  lifter {near:6.1f} m  camera {view:6.1f} m above the ground  {'ok' if ok else 'BAD'}")
    return good


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter); parser.add_argument("--sheet"); args = parser.parse_args()
    flight = Flight(); height, weights, cell = valley_preview.load(); good = check(flight, height, cell)
    if args.sheet:
        from PIL import Image, ImageDraw
        color = valley_preview.shade(height, weights, cell); color[height < valley_preview.WATER] = (.04, .10, .16); rows = []
        for cut in range(5):
            row = []
            for share in (.02, .26, .5, .74, .98):
                where, speed, eye, aim = flight.at(cut, share * flight.seconds(cut)); size = (480, 270)
                rgb = valley_preview.picture(height, color, cell, eye, aim, flight.fov[cut], size); image = Image.fromarray((np.clip(rgb * 1.5, 0, 1)**(1 / 2.2) * 255).astype(np.uint8))
                f = aim - eye; f /= np.linalg.norm(f); r = np.array((-f[1], f[0], 0)); r /= np.linalg.norm(r); u = np.cross(f, r); k = size[0] / 2 / np.tan(np.radians(flight.fov[cut] / 2))
                ahead = np.array((speed[0], speed[1], 0)) / np.hypot(*speed[:2]); side = np.array((-ahead[1], ahead[0], 0)); nose = speed / np.linalg.norm(speed); draw = ImageDraw.Draw(image)
                spot = lambda p: (size[0] / 2 + (p - eye) @ r / max((p - eye) @ f, 1) * k, size[1] / 2 - (p - eye) @ u / max((p - eye) @ f, 1) * k)
                if (where - eye) @ f > 1:
                    draw.line([spot(where + side * 11), spot(where - side * 11)], fill=(255, 60, 40), width=2); draw.line([spot(where + nose * 9), spot(where - nose * 9)], fill=(255, 220, 40), width=2)
                draw.text((4, 4), f"{CUTS[cut]} {share * flight.seconds(cut):.1f}s", fill=(255, 255, 255)); row.append(np.asarray(image))
            rows.append(np.concatenate(row, 1))
        Image.fromarray(np.concatenate(rows, 0)).save(args.sheet)
    raise SystemExit(0 if good else 1)
