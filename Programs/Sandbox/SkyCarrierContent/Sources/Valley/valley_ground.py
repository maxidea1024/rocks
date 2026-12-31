"""The ground as the engine draws it: every level of detail of the terrain, not only the full one.

A subsection has 63 quads and a 64 x 64 part of the height map. Level n draws (64 >> n) vertices per side from mip n, spread evenly
over the 63 quads, and slides every vertex towards its place in the next level before it changes (TerrainVertexFetch.rsh, Terrain
design 2.4 and 5.1). Quads are cut from corner (0, 0) to (1, 1).
"""
import numpy as np

QUADS = 63
LEVELS = 3                                              # the terrain's coarsest level is 2
MORPHS = (0., .25, .5, .75)


def coded(height, scale):
    """Heights in the terrain's own 16 bit steps."""
    return np.clip(np.rint(height / scale * 128) + 32768, 0, 65535).astype(np.uint16)


class Ground:
    def __init__(self, height, cell):
        whole = coded(height, cell).astype(np.int64); self.cell = cell; self.parts = (len(whole) - 1) // QUADS; at = (np.arange(self.parts)[:, None] * QUADS + np.arange(64)).ravel()
        mip = whole[np.ix_(at, at)].reshape(self.parts, 64, self.parts, 64).transpose(0, 2, 1, 3); mips = [mip]
        for _ in range(LEVELS):
            size = mip.shape[-1] // 2; first = np.arange(size) * 2; low, high = first.copy(), first + 1; low[-1] += 1; high[0] -= 1       # the border keeps its own samples
            total = sum(mip[:, :, j[:, None], i] for j in (low, high) for i in (low, high)); mip = np.rint(total / 4).astype(np.int64); mips.append(mip)
        metres = lambda m: (m - 32768) / 128 * cell; self.surfaces = []
        for level in range(LEVELS):
            for morph in MORPHS if level + 1 < LEVELS else (0.,):
                size = 64 >> level; i = np.arange(size); here, after = i * QUADS / (size - 1), (i // 2) * QUADS / (size // 2 - 1)
                heights = metres(mips[level]) * (1 - morph) + metres(mips[level + 1])[:, :, (i // 2)[:, None], i // 2] * morph
                self.surfaces.append((level, morph, here * (1 - morph) + after * morph, heights.astype(np.float32)))

    def at(self, x, y, surface=0):
        """Heights in metres on one surface (0: the full detail)."""
        _, _, places, heights = self.surfaces[surface]; q = [np.clip(np.asarray(v) / self.cell, 0, self.parts * QUADS - 1e-6) for v in (x, y)]
        part = [np.minimum((v // QUADS).astype(int), self.parts - 1) for v in q]; inside = [v - p * QUADS for v, p in zip(q, part)]
        low = [np.clip(np.searchsorted(places, v, "right") - 1, 0, len(places) - 2) for v in inside]; share = [np.clip((v - places[k]) / np.maximum(places[k + 1] - places[k], 1e-9), 0, 1) for v, k in zip(inside, low)]
        get = lambda dy, dx: heights[part[1], part[0], low[1] + dy, low[0] + dx].astype(np.float64); a, b, c, d = get(0, 0), get(0, 1), get(1, 0), get(1, 1); fx, fy = share
        return np.where(fx > fy, a + (b - a) * fx + (d - b) * fy, a + (c - a) * fy + (d - c) * fx)
