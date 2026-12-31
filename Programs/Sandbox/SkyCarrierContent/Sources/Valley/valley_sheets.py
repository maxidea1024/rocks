"""The pictures of the valley's ground: two texture arrays for the layers and one map of the whole valley.

Every kind of ground has a picture for up close (2 to 7 m wide) and one for far away, taken from the air (15 to 80 m wide), so nothing is
a small picture stretched large. The two of a kind get the same mean colour: the change from one to the other does not show.

    T_ValleyGround_BH   colour, height          one slice per entry of SLICES
    T_ValleyGround_NRA  normal XY, roughness, occlusion
    T_ValleyMap         R under trees, G where water runs down, B dry places, A how open the place is to the sky

The originals are from Poly Haven (CC0). They stay outside the repository: VALLEY_ORIGINALS names their folder.

    python valley_sheets.py [--preview <folder>] [--map] [--only <text>]
"""
import argparse
import hashlib
import os
import pathlib

import numpy as np
from PIL import Image
from scipy.ndimage import gaussian_filter, zoom

import valley_ground
import valley_plants

HERE = pathlib.Path(__file__).resolve().parent
OUT = HERE.parent / "Export" / "Valley"
SHEETS = HERE.parent / "Textures" / "ValleyGround"
ORIGINALS = pathlib.Path(os.environ.get("VALLEY_ORIGINALS", "C:/work/rocks-assets/valley-ground-originals"))
SIZE = 2048

# name: Poly Haven asset, width in metres, mean colour (linear) it gets, saturation, md5 of diff, nor_dx, arm and disp at 2k.
SLICES = (
    ("Meadow", "leafy_grass", 2.0, (.079, .092, .032), 1., ("91c82271318a5bbe69182404c6dff730", "47eec13603149d9cbbe7aeaf824a117c", "1ea54cc3044070188a5b524cec83dac2", "540555d31b8bf2d674b818a7e2e61125")),
    ("Forest", "forrest_ground_01", 2.0, (.066, .070, .031), .85, ("cda857d84802f75a7c4e9e4868ead076", "e03d3123694ae92b3dded0faa8222ff9", "79c5204ba03bfd14482b3bb59a5a420d", "a5450e0b6a21239a8cc37faac9ad641c")),
    ("Dry", "withered_grass", 2.0, (.132, .124, .052), 1., ("38a66a21db92da34acdd78a1e6c70b3a", "c2e8888901fc6df4b0e4ce05399cc8e5", "8f82a947ac2db42befe1bce04b7ab0f1", "a6d219647337243e13f4ec72ea24c53e")),
    ("Scree", "rocky_trail", 2.0, (.165, .140, .108), .8, ("b30275e28ce5cdcea7b2e027b662e446", "456ebbf17d07fc0cbe0535e134c95afb", "58912210d470fa89645fdcf78b864d7d", "ffd41dcf54282ede6cde77f6a8d7be0f")),
    ("Rock", "marble_cliff_02", 6.8, (.190, .176, .155), .5, ("64f6436c42f59d637752b0fa62d99afc", "ab5329d76867361dcfdcde9569a4e602", "159f4c22aa3cab5993090b97ea359185", "18e0cce30dc64c836c6d32f52d28424a")),
    ("Track", "rocks_ground_03", 3.0, (.168, .140, .102), .75, ("b1880baa855a13aa29c063721e1175f2", "40ee0d0955ee276d9638d11c670fac37", "aedb7e2faf13392bd74d2bd963ebb76d", "c8ad47fde5a37b48a1e27f634d776c6d")),
    ("MeadowFar", "aerial_grass_rock", 15.0, (.079, .092, .032), .7, ("114960c35c481881102fa82ccad17030", "17e256cc59a176f8ca3e9705d4ae6d94", "f7759ea8bcd895db1bf0e2e07d027c84", "9934919189ea7d4f7e233bfeeb667f6f")),
    ("ScreeFar", "aerial_rocks_01", 80.0, (.165, .140, .108), .8, ("6718fb0c3398d08cff997c311eca5809", "39a935b4d8c01479ae9e8b19a7752bf3", "8b9e6d7f66df6850d8508d0ebddcd44c", "0f3d1017ec2a4a7cd926d06801c32c83")),
    ("RockFar", "aerial_rocks_04", 80.0, (.190, .176, .155), .5, ("81c67c77ad22947494a8a51db62c58c6", "1f5332627655fceaebbd670dbe67144b", "838cc127f60c8544f5afb52e0fd09c9f", "9b440062e8e958d7e3e26451a1b5b984")),
)
NAMES = tuple(s[0] for s in SLICES)
# How far the hue goes to that mean colour (0: only the brightness). Grass and bare rock in one picture: pulling one gives the other a wrong colour.
HUE = {"MeadowFar": 1., "Meadow": 1., "ScreeFar": .6, "RockFar": .6}
# How far every texel of a picture of grass goes to that hue by itself: the scans have pink and orange litter between the blades, which turns
# the whole meadow brown once it is smaller than a pixel. The rest of the difference stays, so stones in it are still paler than the grass.
GREEN = {"MeadowFar": .40, "Meadow": .50}
# A single white stone shows every repeat of its picture: nothing in these is brighter than so many times the mean.
BRIGHTEST = {"Track": 1.3}


def linear(c):
    return np.where(c <= .04045, c / 12.92, ((c + .055) / 1.055)**2.4)


def encoded(c):
    c = np.clip(c, 0, 1); return np.where(c <= .0031308, c * 12.92, 1.055 * c**(1 / 2.4) - .055)


def original(asset, kind, md5):
    path = ORIGINALS / f"{asset}_{kind}_2k.png"
    if not path.exists():
        raise SystemExit(f"{path} is missing: get it from https://polyhaven.com/a/{asset} (2K, PNG) or set VALLEY_ORIGINALS")
    if (found := hashlib.md5(path.read_bytes()).hexdigest()) != md5:
        raise SystemExit(f"{path.name}: md5 {found}, expected {md5}")
    picture = np.asarray(Image.open(path)); picture = picture.astype(np.float64) / (65535 if picture.dtype == np.uint16 or picture.max() > 255 else 255)
    return picture.reshape(*picture.shape[:2], -1)


def even(channel, width):
    """Takes out what is brighter or darker over more than a part of the picture: that is what the eye sees repeat."""
    wide = gaussian_filter(channel, SIZE * width, mode="wrap"); return wide / wide.mean()


def pack(name, asset, metres, mean, saturation, md5):
    colour, normal, arm, height = (original(asset, kind, m) for kind, m in zip(("diff", "nor_dx", "arm", "disp"), md5))
    colour = linear(colour[..., :3]); grey = (colour @ (.2126, .7152, .0722))[..., None]; colour = grey + (colour - grey) * saturation
    if share := GREEN.get(name):
        colour += (grey * np.array(mean) / np.dot(mean, (.2126, .7152, .0722)) - colour) * share
    if most := BRIGHTEST.get(name):
        light = colour @ (.2126, .7152, .0722); light = light / light.mean() / most; colour *= (np.tanh(light) / np.maximum(light, 1e-4))[..., None]
    colour /= (even(colour @ (.2126, .7152, .0722), .11)**(.85 if metres < 10 else .5))[..., None]; gain = np.array(mean) / colour.mean((0, 1)); light = np.dot(mean, (.2126, .7152, .0722)) / np.dot(colour.mean((0, 1)), (.2126, .7152, .0722)); colour *= light * (gain / light)**HUE.get(name, .8)
    height = height[..., 0]; height = height - gaussian_filter(height, SIZE * .15, mode="wrap") * .7; low, high = np.percentile(height, (1, 99)); height = np.clip((height - low) / (high - low), 0, 1)
    xy = normal[..., :2] * 2 - 1; slope = xy / np.sqrt(np.maximum(1 - (xy**2).sum(-1), 1e-4))[..., None]; slope -= slope.mean((0, 1)); xy = slope / np.sqrt(1 + (slope**2).sum(-1))[..., None]      # a scan can lean to one side
    byte = lambda *parts: (np.clip(np.dstack(parts), 0, 1) * 255 + .5).astype(np.uint8)
    return byte(encoded(colour), height), byte(xy * .5 + .5, arm[..., 1], arm[..., 0])


def flow(height, cell, rounds=220):
    """How much water comes down through every place, 0..1: rain walks down the land and leaves a trace."""
    n = len(height); smooth = gaussian_filter(height, 1.5); gy, gx = np.gradient(smooth, cell); rng = np.random.default_rng(7); trace = np.zeros(n * n)
    y, x = (rng.uniform(0, n - 1.001, 900000) for _ in range(2)); steep = np.hypot(gx, gy) + 1e-3; way_x, way_y = -gx / steep, -gy / steep
    vx, vy = np.zeros_like(x), np.zeros_like(y)
    for _ in range(rounds):
        i, j = np.rint(y).astype(int), np.rint(x).astype(int); np.add.at(trace, i * n + j, 1.); vx = vx * .55 + way_x[i, j] * .45; vy = vy * .55 + way_y[i, j] * .45
        x, y = np.clip(x + vx, 0, n - 1), np.clip(y + vy, 0, n - 1)
    trace = gaussian_filter(np.log1p(trace.reshape(n, n)), .7); low, high = np.percentile(trace, (45, 99.3)); return np.clip((trace - low) / (high - low), 0, 1)


def valley_map():
    height, _, cell, _ = valley_ground.read_ground(OUT / "valley.ground"); n = len(height); _, plants = valley_plants.read(); wood = np.zeros((n, n))
    for kind, items in plants.items():
        if (share := {"Fir": 1., "Bro": 1.1, "Sma": .35, "Sap": .3}.get(kind[:3])) is None:
            continue
        j, i = np.clip(np.rint(items[:, :2].T / cell).astype(int), 0, n - 1); np.add.at(wood, (i, j), share)
    wood = gaussian_filter(wood, 2.4) * 2 * np.pi * 2.4**2; wood = 1 - np.exp(-wood * .34)
    gy, gx = np.gradient(gaussian_filter(height, 2), cell); sunny = np.clip((-.589 * gx - .754 * gy) * .9 + .45, 0, 1); x, y = np.meshgrid(np.arange(n) * cell, np.arange(n) * cell)
    patches = valley_plants.fractal(x / 95, y / 95, 4, 4711) * .5 + valley_plants.fractal(x / 420, y / 420, 3, 4712) * .6; water = flow(height, cell)
    dry = np.clip(.5 + patches * .75 + (sunny - .5) * .6 - water * .45 - wood * .3, 0, 1)
    # Open to the sky: how the place lies against the land round it, at three sizes.
    closed = sum(share * np.clip((gaussian_filter(height, s) - height) / (s * cell * .22), -1, 1) for s, share in ((1.6, .3), (5, .4), (16, .3))); open_ = np.clip(.72 - .5 * closed, 0, 1)
    whole = np.dstack((wood, water, dry, open_)); whole = np.dstack([zoom(whole[..., k], SIZE / n, order=1, grid_mode=True, mode="nearest") for k in range(4)]); return (np.clip(whole, 0, 1) * 255 + .5).astype(np.uint8)


def main():
    options = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter); options.add_argument("--preview", type=pathlib.Path); options.add_argument("--map", action="store_true", help="only the map"); options.add_argument("--only", default="", help="only the pictures whose name has this text"); options = options.parse_args()
    SHEETS.mkdir(parents=True, exist_ok=True); shown = []
    if not options.map:
        for entry in (s for s in SLICES if options.only in s[0]):
            for suffix, picture in zip(("BH", "NRA"), pack(*entry)):
                Image.fromarray(picture).save(SHEETS / f"T_ValleyGround_{suffix}_{entry[0]}.png"); shown += [picture[..., :3]] if suffix == "BH" else []
            print(entry[0], entry[1], f"{entry[2]:g} m", flush=True)
    if options.only:
        return
    chart = valley_map(); Image.fromarray(chart).save(SHEETS / "T_ValleyMap.png"); print("map", *(f"{v:.2f}" for v in chart.mean((0, 1)) / 255))
    if options.preview:
        options.preview.mkdir(parents=True, exist_ok=True)
        if shown:       # three by three of each, as it lies on the ground
            tiles = [np.tile(np.asarray(Image.fromarray(s).resize((220, 220), Image.LANCZOS)), (3, 3, 1)) for s in shown]; Image.fromarray(np.concatenate([np.concatenate(tiles[i:i + 3], 1) for i in range(0, 9, 3)])).save(options.preview / "slices.jpg", quality=92)
        Image.fromarray(np.concatenate([np.concatenate([chart[::2, ::2, a], chart[::2, ::2, b]], 1) for a, b in ((0, 1), (2, 3))])).save(options.preview / "map.jpg", quality=92)


if __name__ == "__main__":
    main()
