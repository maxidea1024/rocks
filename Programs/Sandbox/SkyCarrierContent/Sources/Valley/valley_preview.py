"""Quick pictures of the valley without the engine: a map from above and views from given cameras. For choosing the land and the
flight, not for judging the look.

    python valley_preview.py <out folder> [--quick] [--view name x y z tx ty tz fov]...    (metres in the land's own frame)
"""
import argparse
import pathlib

import numpy as np
from numba import njit, prange
from PIL import Image

HERE = pathlib.Path(__file__).parent
SUN = np.array((.589, .754, .292))                          # towards the sun: yaw 52, pitch 17 degrees, as in the demo
WATER = 14.0
COLORS = np.array(((.115, .135, .035), (.21, .165, .095), (.17, .155, .135), (.30, .25, .17)))   # grass, scree, rock, track


def load(quick=False):
    data = np.load(HERE.parent / "Export" / "Valley" / ("land_quick.npz" if quick else "land.npz"))
    return data["height"].astype(np.float32), data["weights"].astype(np.float32) / 255, float(data["cell"])


@njit(cache=True)
def at(height, x, y):
    n = height.shape[0]
    x = min(max(x, 0.), n - 1.001); y = min(max(y, 0.), n - 1.001)
    i = int(x); j = int(y); fx = x - i; fy = y - j
    return (height[j, i] * (1 - fx) + height[j, i + 1] * fx) * (1 - fy) + (height[j + 1, i] * (1 - fx) + height[j + 1, i + 1] * fx) * fy


@njit(cache=True, parallel=True)
def shadows(height, cell, sun):
    n = height.shape[0]; out = np.ones((n, n), np.float32); flat = (sun[0]**2 + sun[1]**2)**.5; top = height.max()
    for j in prange(n):
        for i in range(n):
            x = float(i); y = float(j); z = height[j, i] + 1.5
            for step in range(1, 900):
                x += sun[0] / flat; y += sun[1] / flat; z += sun[2] / flat * cell
                if z > top or x < 0 or y < 0 or x > n - 1.01 or y > n - 1.01:
                    break
                if at(height, x, y) > z:
                    out[j, i] = 0.; break
    return out


@njit(cache=True, parallel=True)
def view(height, color, cell, eye, right, up, forward, tangent, w, h, haze):
    out = np.zeros((h, w, 3), np.float32); n = height.shape[0]; top = height.max()
    for r in prange(h):
        for c in range(w):
            dx = (c + .5) / w * 2 - 1; dy = (1 - (r + .5) / h * 2) * h / w
            d = forward + right * dx * tangent + up * dy * tangent
            d = d / (d[0]**2 + d[1]**2 + d[2]**2)**.5
            t = 2.; hit = False
            while t < 16000.:
                x = (eye[0] + d[0] * t) / cell; y = (eye[1] + d[1] * t) / cell; z = eye[2] + d[2] * t
                if z > top and d[2] > 0:
                    break
                ground = max(at(height, x, y), WATER) if (x >= 0 and y >= 0 and x < n - 1 and y < n - 1) else WATER
                if z < ground:
                    hit = True; break
                t += max((z - ground) * .35, cell * .25, t * .0008)
            sky = np.array((.30, .42, .62)) * (1 - .55 * max(d[2], 0.)) + np.array((.25, .20, .12)) * (1 - min(abs(d[2]) * 5, 1.))
            if hit:
                i = min(max(int((eye[0] + d[0] * t) / cell + .5), 0), n - 1); j = min(max(int((eye[1] + d[1] * t) / cell + .5), 0), n - 1)
                fog = 1 - np.exp(-t / haze)
                wet = eye[2] + d[2] * t < WATER + .4
                mirror = np.array((.03, .06, .07)) + np.array((.34, .46, .62)) * (1 - abs(d[2]))**4
                out[r, c] = (mirror if wet else color[j, i].astype(np.float64)) * (1 - fog) + sky * fog
            else:
                out[r, c] = sky
    return out


def shade(height, weights, cell):
    gy, gx = np.gradient(height, cell)
    normal = np.dstack([-gx, -gy, np.ones_like(height)]); normal /= np.linalg.norm(normal, axis=2, keepdims=True)
    lit = np.clip(normal @ SUN, 0, 1) * shadows(height, cell, SUN)
    return (weights @ COLORS[:weights.shape[2]]) * (lit[..., None] * np.array((3.6, 3.1, 2.4)) + (.5 + .5 * normal[..., 2:]) * np.array((.55, .70, .95)))


def save(path, rgb):
    Image.fromarray((np.clip(rgb * 1.5, 0, 1)**(1 / 2.2) * 255).astype(np.uint8)).save(path)


def picture(height, color, cell, eye, target, fov, size=(960, 540), haze=9000.):
    eye, target = np.array(eye, float), np.array(target, float)
    forward = target - eye; forward /= np.linalg.norm(forward)
    right = np.array((-forward[1], forward[0], 0.)); right /= np.linalg.norm(right)      # +Y is to the right of +X
    return view(height, color.astype(np.float32), cell, eye, right, np.cross(forward, right), forward, np.tan(np.radians(fov / 2)), *size, haze)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("out"); parser.add_argument("--quick", action="store_true")
    parser.add_argument("--view", nargs=8, action="append", default=[])
    args = parser.parse_args()
    out = pathlib.Path(args.out); height, weights, cell = load(args.quick); color = shade(height, weights, cell)
    color[height < WATER] = (.04, .10, .16)
    save(out / "map.png", color[::-1][::max(1, len(height) // 1000), ::max(1, len(height) // 1000)])
    for name, *numbers in args.view:
        v = [float(x) for x in numbers]
        save(out / f"{name}.png", picture(height, color, cell, v[:3], v[3:6], v[6]))
