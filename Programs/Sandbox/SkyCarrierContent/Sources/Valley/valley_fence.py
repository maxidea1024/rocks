"""The rail fence beside the lake road: two pieces of 6 m along X from 0, which the splines of the terrain lay end to end. Posts of split
wood stand 3 m apart and reach under the ground, three rails run on their road side. A rail has the same place and shape at both ends, so
that any piece fits any other. The wood is rough_wood of Poly Haven (CC0). Metres, z up.

    python valley_fence.py <folder of the texture>
"""
import pathlib
import sys

import numpy as np
from PIL import Image

from valley_trees import OUT, TEXTURES, Mesh

LENGTH, SIDES = 6.0, 8
RAILS = (.44, .80, 1.13)                                # metres: how high the rails run
POSTS = (1.5, 4.5)
TOP, FOOT = 1.32, -.55                                  # metres: the post above and under the ground


def beam(rings, radii, u, v, shade):
    """A closed side along the rings (centre points) with a radius for every ring and corner. (position, normal, uv, colour) by corner."""
    rings, radii = np.asarray(rings, float), np.asarray(radii, float); along = np.gradient(rings, axis=0); along /= np.linalg.norm(along, axis=1, keepdims=True)
    side = np.cross(along, (0., 1., 0.) if abs(along[0, 1]) < .7 else (1., 0., 0.)); side /= np.linalg.norm(side, axis=1, keepdims=True); up = np.cross(side, along)
    angle = np.arange(SIDES + 1) * 2 * np.pi / SIDES; radii = np.concatenate((radii, radii[:, :1]), 1)
    out = side[:, None] * np.cos(angle)[None, :, None] + up[:, None] * np.sin(angle)[None, :, None]; p = rings[:, None] + out * radii[..., None]
    girth = 2 * np.pi * radii.mean(); uv = np.stack(np.broadcast_arrays(u + girth * angle[None] / (2 * np.pi), np.asarray(v, float)[:, None]), -1); c = np.ones((*p.shape[:2], 4)); c[..., 0] = np.asarray(shade, float)[:, None]
    i, j = (a.ravel() for a in np.meshgrid(np.arange(len(rings) - 1), np.arange(SIDES), indexing="ij")); corner = [(i, j), (i + 1, j + 1), (i + 1, j), (i, j), (i, j + 1), (i + 1, j + 1)]
    pick = lambda a: np.stack([a[x, y] for x, y in corner], 1).reshape(-1, a.shape[-1]); return pick(p), pick(out), pick(uv), pick(c)


def cap(ring, middle, up, u):
    """The cut end of a post: a low cone, dark in the grain."""
    n = len(ring) - 1; p, uv = [], []
    for k in range(n):
        p += [middle, ring[k], ring[k + 1]]; uv += [(u + .06, .5), (u + .06 + (ring[k] - middle)[0], .5 + (ring[k] - middle)[1]), (u + .06 + (ring[k + 1] - middle)[0], .5 + (ring[k + 1] - middle)[1])]
    p = np.array(p); return p, np.tile(up, (len(p), 1)), np.array(uv), np.tile((.82, 1., 1., 1.), (len(p), 1))


def turned_out(part):
    """Turns triangles whose winding looks away from their normals."""
    p, n, uv, c = (a.reshape(-1, 3, a.shape[-1]).copy() for a in part); inside = np.einsum("ij,ij->i", np.cross(p[:, 1] - p[:, 0], p[:, 2] - p[:, 0]), n.mean(1)) < 0
    for a in (p, n, uv, c):
        a[inside] = a[inside][:, ::-1]
    return tuple(a.reshape(-1, a.shape[-1]) for a in (p, n, uv, c))


def piece(letter):
    rng = np.random.default_rng(90 + ord(letter)); same = np.random.default_rng(4); mesh = Mesh()
    x = np.linspace(0, LENGTH, 13); hold = np.sin(np.pi * x / LENGTH)**.5; hold[[0, -1]] = 0       # 0 at the ends, where the next piece goes on
    for k, height in enumerate(RAILS):
        shape = .048 * (1 + same.uniform(-.16, .16, SIDES)); shape[[0, 4]] *= .82                   # split, not turned: flatter on two sides
        y = np.full(13, .105) + hold * rng.normal(0, .012, 13); z = height + hold * rng.normal(0, .014, 13) - (.05 if letter == "B" and k == 2 else .012) * np.sin(np.pi * x / LENGTH)**2
        radii = shape[None] * (1 + hold[:, None] * rng.uniform(-.13, .13, (13, 1)) + hold[:, None] * rng.uniform(-.06, .06, (13, SIDES)))
        mesh.add("Fence", *turned_out(beam(np.stack((x, y, z), 1), radii, .31 * k + .1, x, np.where(np.abs(x[:, None] - POSTS).min(1) < .3, .84, 1.))))
    for k, at in enumerate(POSTS):
        top = TOP + rng.uniform(-.07, .06); z = np.array((FOOT, -.02, .12, .5, .9, top - .05, top)); lean = rng.normal(0, .016, 2); q = np.stack((at + rng.normal(0, .03) + lean[0] * z, lean[1] * z, z), 1)
        shape = .078 * (1 + rng.uniform(-.14, .14, SIDES)); radii = shape[None] * np.array((1.08, 1.06, 1.02, 1., .98, .95, .84))[:, None] * (1 + rng.uniform(-.04, .04, (7, SIDES)))
        side = turned_out(beam(q, radii, .47 * k + .21, z + .37 * k, (.45, .55, .75, .95, 1., 1., 1.))); mesh.add("Fence", *side)
        angle = np.arange(SIDES + 1) * 2 * np.pi / SIDES; rim = side[0][np.abs(side[0][:, 2] - top) < .004 + .03]; ring = np.unique(np.round(rim[rim[:, 2] > top - .02], 5), axis=0); middle = q[-1] + (0, 0, .012)
        ring = ring[np.argsort(np.arctan2(*(ring - middle)[:, 1::-1].T))]; mesh.add("Fence", *turned_out(cap(np.concatenate((ring, ring[:1])), middle, (0., 0., 1.), .47 * k)))
    return mesh


def write(folder, out=OUT, textures=TEXTURES):
    for letter in "AB":
        mesh = piece(letter); mesh.save(out / f"SM_ValleyFence{letter}.glb"); print("ValleyFence" + letter, mesh.triangles(), "triangles")
    for name, end in (("rough_wood_diff_2k.jpg", "C"), ("rough_wood_nor_gl_2k.jpg", "N")):
        picture = np.asarray(Image.open(folder / name).convert("RGB").resize((1024, 1024), Image.LANCZOS)).copy()
        if end == "N":
            picture[..., 1] = 255 - picture[..., 1]                    # OpenGL to DirectX
        Image.fromarray(picture).save(textures / f"T_ValleyFence_{end}.png")


if __name__ == "__main__":
    write(pathlib.Path(sys.argv[1]))
