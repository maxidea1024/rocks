"""Plume data port golden tables computed from a float32 transcription of UE 5.8 Niagara CPU code.

Design: Docs/Design/Plume/09-DataPorts/09.12-Pu8fDataPorts.ko.md 9.12.2 and 9.12.7.

Every operation runs in numpy float32 in the order UE NiagaraSimplexNoise.cpp evaluates it, so
each intermediate rounds to float32 exactly like the C++ code compiled without FMA contraction.

Usage:
    python Tools/PlumeUeGraphImport/port_goldens.py --curl-noise <output header>
"""

import argparse
import sys

import numpy as np

F = np.float32

PCG_MULTIPLIER = 1664525
PCG_INCREMENT = 1013904223
UINT32_MASK = 0xFFFFFFFF
INT32_RANGE_END = 2147483648.0

SEED_OFFSET_SCALE = F(1.0) / F(100.0)
GRADIENT_SCALE = (F(1.0) / F(0x4000), F(1.0) / F(0x2000), F(1.0) / F(0x1000))
GRADIENT_BITS = (0x8000, 0x4000, 0x2000)
SKEW_FACTOR = F(1.0) / F(3.0)
UNSKEW_FACTOR = F(1.0) / F(6.0)
CORNER_OFFSET_1 = F(1.0) / F(6.0)
CORNER_OFFSET_2 = F(1.0) / F(3.0)
CORNER_OFFSET_3 = F(0.5)
CORNER_HASH_SCALE = F(6.0)
CORNER_HASH_BIAS = F(0.5)
SMOOTH_SCALE = F(1024.0) / F(375.0)

# Seeds cover zero, small, a typical editor value and the uint32 edge.
CURL_SEEDS = (0, 1, 12345, 0xFFFFFFFF)

# Points cover the origin, fractions on both sides of lattice planes, negatives, large values,
# corners outside int32 after the x6 hash scale (UE x64 truncation, both signs) and NaN·infinity.
# At +-1e11 the float spacing (8192) absorbs every seed offset (all below 4096), so the three
# components stay equal, every corner lands on the point (rel 0) and the corner hash of 6e11 reaches
# the output: above int32 it truncates to INT_MIN, below it truncates to INT_MIN and the floor
# borrow wraps to 0x7FFFFFFF. A saturating floor or a floor without the wrap changes these values.
CURL_POINTS = (
    (0.0, 0.0, 0.0),
    (0.25, -0.5, 0.75),
    (1.0, 2.0, 3.0),
    (-3.375, 4.125, -0.0625),
    (17.5, -42.25, 8.0),
    (12345.678, -9876.543, 4321.0),
    (4.0e8, -4.0e8, 1.0),
    (float("nan"), 0.5, 0.5),
    (float("inf"), 1.0, 2.0),
    (1.0e11, 1.0e11, 1.0e11),
    (-1.0e11, -1.0e11, -1.0e11),
)


def rand3d_pcg16(p):
    x = (int(p[0]) & UINT32_MASK) * PCG_MULTIPLIER + PCG_INCREMENT & UINT32_MASK
    y = (int(p[1]) & UINT32_MASK) * PCG_MULTIPLIER + PCG_INCREMENT & UINT32_MASK
    z = (int(p[2]) & UINT32_MASK) * PCG_MULTIPLIER + PCG_INCREMENT & UINT32_MASK
    for _ in range(2):
        x = (x + y * z) & UINT32_MASK
        y = (y + z * x) & UINT32_MASK
        z = (z + x * y) & UINT32_MASK
    return (x >> 16, y >> 16, z >> 16)


def ue_trunc_to_int(value):
    if not (float(value) >= -INT32_RANGE_END and float(value) < INT32_RANGE_END):
        return -0x80000000
    return int(float(value))


def ue_floor_to_int(value):
    truncated = ue_trunc_to_int(value)
    borrow = 1 if F(truncated) > value else 0
    result = (truncated - borrow) & UINT32_MASK
    return result - 0x100000000 if result >= 0x80000000 else result


def ue_clamp(value, minimum, maximum):
    # UE FMath::Clamp = Max(Min(X, Max), Min) with Min(A, B) = A < B ? A : B, Max(A, B) = B < A ? A : B.
    upper = value if value < maximum else maximum
    return upper if minimum < upper else minimum


def simplex_gvec(rand):
    return [F(rand & GRADIENT_BITS[axis]) * GRADIENT_SCALE[axis] - F(1.0) for axis in range(3)]


def dot(a, b):
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def simplex_offset(seed):
    lane = seed - 0x100000000 if seed >= 0x80000000 else seed
    rand = rand3d_pcg16((lane, lane, lane))
    return [F(rand[axis]) * SEED_OFFSET_SCALE for axis in range(3)]


def jacobian_simplex(v):
    skew = (v[0] + v[1] + v[2]) * SKEW_FACTOR
    tet = [np.floor(v[axis] + skew) for axis in range(3)]
    unskew = (tet[0] + tet[1] + tet[2]) * UNSKEW_FACTOR
    base = [tet[axis] - unskew for axis in range(3)]
    f = [v[axis] - base[axis] for axis in range(3)]
    g = [F(1.0) if f[0] >= f[1] else F(0.0), F(1.0) if f[1] >= f[2] else F(0.0),
         F(1.0) if f[2] >= f[0] else F(0.0)]
    h = [F(1.0) - g[2], F(1.0) - g[0], F(1.0) - g[1]]
    corners = [
        base,
        [base[axis] + (min(g[axis], h[axis]) - CORNER_OFFSET_1) for axis in range(3)],
        [base[axis] + (max(g[axis], h[axis]) - CORNER_OFFSET_2) for axis in range(3)],
        [base[axis] + CORNER_OFFSET_3 for axis in range(3)],
    ]

    jacobian = [[F(0.0)] * 4 for _ in range(3)]
    for corner in corners:
        rel = [v[axis] - corner[axis] for axis in range(3)]
        cell = [ue_floor_to_int(CORNER_HASH_SCALE * corner[axis] + CORNER_HASH_BIAS)
                for axis in range(3)]
        rand = rand3d_pcg16(cell)
        gradients = [simplex_gvec(rand[row]) for row in range(3)]
        grad = [dot(gradients[row], rel) for row in range(3)]
        squared = dot(rel, rel)
        s = ue_clamp(squared + squared, F(0.0), F(1.0))
        value = SMOOTH_SCALE * (F(1.0) + s * (F(-3.0) + s * (F(3.0) - s)))
        derivative = SMOOTH_SCALE * (F(-12.0) + s * (F(24.0) - s * F(12.0)))
        for row in range(3):
            scaled = derivative * grad[row]
            for axis in range(3):
                jacobian[row][axis] = jacobian[row][axis] + (
                    value * gradients[row][axis] + scaled * rel[axis])
            jacobian[row][3] = jacobian[row][3] + value * grad[row]
    return jacobian


def curl_noise(v):
    j = jacobian_simplex(v)
    return [j[1][2] - j[2][1], j[2][0] - j[0][2], j[0][1] - j[1][0]]


def bits(value):
    return int(np.array([value], dtype=np.float32).view(np.uint32)[0])


def hex_bits(values):
    return ", ".join("0x%08Xu" % bits(value) for value in values)


def curl_noise_header():
    with np.errstate(all="ignore"):
        points = [[F(component) for component in point] for point in CURL_POINTS]
        offsets = [simplex_offset(seed) for seed in CURL_SEEDS]
        values = []
        for offset in offsets:
            values.append([curl_noise([point[axis] + offset[axis] for axis in range(3)])
                           for point in points])

    lines = [
        "#pragma once",
        "",
        "#include <Base/Types.h>",
        "",
        "// Generated by Tools/PlumeUeGraphImport/port_goldens.py --curl-noise. Do not edit.",
        "// UE 5.8 Niagara CPU curl noise(NiagaraSimplexNoise.cpp)를 float32로 옮긴 모의의 비트다",
        "// (Docs/Design/Plume/09-DataPorts/09.12-Pu8fDataPorts.ko.md 9.12.7절).",
        "namespace rocks::plume_curl_noise_goldens {",
        "",
        "inline constexpr uint32 SeedCount = %d;" % len(CURL_SEEDS),
        "inline constexpr uint32 PointCount = %d;" % len(CURL_POINTS),
        "inline constexpr uint32 Axes = 3;",
        "",
        "inline constexpr uint32 Seeds[SeedCount] = {%s};"
        % ", ".join("0x%08Xu" % seed for seed in CURL_SEEDS),
        "",
        "// 표본 점(xyz float 비트)이다.",
        "inline constexpr uint32 Points[PointCount][Axes] = {",
    ]
    lines += ["    {%s}," % hex_bits(point) for point in points]
    lines += ["};", "", "// seed마다 offset(xyz float 비트)이다.",
              "inline constexpr uint32 Offsets[SeedCount][Axes] = {"]
    lines += ["    {%s}," % hex_bits(offset) for offset in offsets]
    lines += ["};", "", "// seed·점마다 SampleNoiseField(점 + offset) 값(xyz float 비트)이다.",
              "inline constexpr uint32 Values[SeedCount][PointCount][Axes] = {"]
    for seed_values in values:
        lines.append("    {")
        lines += ["        {%s}," % hex_bits(value) for value in seed_values]
        lines.append("    },")
    lines += ["};", "", "} // namespace rocks::plume_curl_noise_goldens", ""]
    return "\n".join(lines)


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--curl-noise", metavar="HEADER", required=True,
                        help="write the curl noise golden header to HEADER")
    args = parser.parse_args(argv)
    with open(args.curl_noise, "w", encoding="utf-8", newline="\n") as output:
        output.write(curl_noise_header())
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
