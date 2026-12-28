"""Plume data port golden tables computed from a float32 transcription of UE 5.8 Niagara CPU code.

Design: Docs/Design/Plume/09-DataPorts/09.12-Pu8fDataPorts.ko.md 9.12.2 and 9.12.7 (curl noise),
Docs/Design/Plume/09-DataPorts/09.19-Pu8g2DebugDrawPort.ko.md 9.19.11 (debug draw),
Docs/Design/Plume/09-DataPorts/09.20.8-Pu8g3SampleTables.ko.md (weighted alias table),
Docs/Design/Plume/09-DataPorts/09.20.9-Pu8g3UvMapping.ko.md (UV triangle lookup, double like UE FVector2D).

Every operation runs in numpy float32 in the order UE evaluates it (NiagaraSimplexNoise.cpp,
NiagaraDataInterfaceDebugDraw.cpp), so each intermediate rounds to float32 like the C++ code compiled
without FMA contraction. Debug draw sines and cosines come from the correctly rounded double value,
so the C++ comparison allows a few ulp of the case scale (sinf implementations differ).

Usage:
    python Tools/PlumeUeGraphImport/port_goldens.py --curl-noise <output header>
    python Tools/PlumeUeGraphImport/port_goldens.py --debug-draw <output header>
    python Tools/PlumeUeGraphImport/port_goldens.py --alias <output header>
    python Tools/PlumeUeGraphImport/port_goldens.py --uv <output header>
"""

import argparse
import math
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


# ---------------------------------------------------------------------------------------------
# Debug draw (UE NiagaraDataInterfaceDebugDraw.cpp 41-425 shape lines, 640-1078 persistent draws).

DD_PI = F(3.1415926535897932)
DD_SMALL_NUMBER = F(1.0e-8)
DD_OPPOSITE_THRESHOLD = F(1.0e-6)
DD_COLOR_SCALE = F(255.0)
DD_ZERO = (F(0.0), F(0.0), F(0.0))
DD_ONE = (F(1.0), F(1.0), F(1.0))
DD_X = (F(1.0), F(0.0), F(0.0))
DD_Y = (F(0.0), F(1.0), F(0.0))
DD_Z = (F(0.0), F(0.0), F(1.0))
DD_IDENTITY = (F(0.0), F(0.0), F(0.0), F(1.0))
DD_WHITE = (F(1.0), F(1.0), F(1.0), F(1.0))
DD_RED = (F(1.0), F(0.0), F(0.0), F(1.0))
DD_GREEN = (F(0.0), F(1.0), F(0.0), F(1.0))
DD_BLUE = (F(0.0), F(0.0), F(1.0), F(1.0))
DD_VM_TRUE = -1
DD_VM_FALSE = 0


def dd_sin(value):
    return F(math.sin(float(value)))


def dd_cos(value):
    return F(math.cos(float(value)))


def v_add(a, b):
    return tuple(F(x + y) for x, y in zip(a, b))


def v_sub(a, b):
    return tuple(F(x - y) for x, y in zip(a, b))


def v_mul(a, b):
    return tuple(F(x * y) for x, y in zip(a, b))


def v_scale(a, s):
    return tuple(F(x * F(s)) for x in a)


def v_div(a, s):
    return tuple(F(x / F(s)) for x in a)


def v_abs(a):
    return tuple(F(abs(x)) for x in a)


def v_cross(a, b):
    return (F(a[1] * b[2] - a[2] * b[1]), F(a[2] * b[0] - a[0] * b[2]), F(a[0] * b[1] - a[1] * b[0]))


def v_dot(a, b):
    return F(F(F(a[0] * b[0]) + F(a[1] * b[1])) + F(a[2] * b[2]))


def v_lerp_mask(a, mask):
    # UE FMath::Lerp(A, A.GetAbs(), Mask) = A + Mask * (|A| - A).
    absolute = v_abs(a)
    return tuple(F(x + F(m * F(y - x))) for x, y, m in zip(a, absolute, mask))


def q_rotate(q, v):
    # UE TQuat::RotateVector: T = 2 (Q x V); V + W T + (Q x T).
    axis = (q[0], q[1], q[2])
    twice = v_scale(v_cross(axis, v), F(2.0))
    return v_add(v_add(v, v_scale(twice, q[3])), v_cross(axis, twice))


def q_mul(a, b):
    # Hamilton product, UE order (b first, then a).
    ax, ay, az, aw = a
    bx, by, bz, bw = b
    return (F(F(F(aw * bx) + F(ax * bw)) + F(F(ay * bz) - F(az * by))),
            F(F(F(aw * by) - F(ax * bz)) + F(F(ay * bw) + F(az * bx))),
            F(F(F(aw * bz) + F(ax * by)) - F(F(ay * bx) - F(az * bw))),
            F(F(F(aw * bw) - F(ax * bx)) - F(F(ay * by) + F(az * bz))))


def q_normalize(q):
    square_sum = F(F(F(F(q[0] * q[0]) + F(q[1] * q[1])) + F(q[2] * q[2])) + F(q[3] * q[3]))
    if square_sum >= DD_SMALL_NUMBER:
        scale = F(F(1.0) / F(math.sqrt(float(square_sum))))
        return tuple(F(c * scale) for c in q)
    return DD_IDENTITY


def find_between(a, b, norm_ab):
    w = F(norm_ab + v_dot(a, b))
    if w >= F(DD_OPPOSITE_THRESHOLD * norm_ab):
        result = v_cross(a, b) + (w,)
    else:
        x, y, z = abs(a[0]), abs(a[1]), abs(a[2])
        basis = (F(0.0), F(1.0), F(0.0)) if (x > y and x > z) else (F(-1.0), F(-0.0), F(-0.0))
        result = v_cross(a, basis) + (F(0.0),)
    return q_normalize(result)


def find_between_normals(a, b):
    return find_between(a, b, F(1.0))


def find_between_vectors(a, b):
    a2 = F(F(F(a[0] * a[0]) + F(a[1] * a[1])) + F(a[2] * a[2]))
    b2 = F(F(F(b[0] * b[0]) + F(b[1] * b[1])) + F(b[2] * b[2]))
    return find_between(a, b, F(math.sqrt(float(F(a2 * b2)))))


def safe_normal(v):
    square_sum = F(F(F(v[0] * v[0]) + F(v[1] * v[1])) + F(v[2] * v[2]))
    if square_sum == F(1.0):
        return v
    if square_sum < DD_SMALL_NUMBER:
        return DD_ZERO
    scale = F(F(1.0) / F(math.sqrt(float(square_sum))))
    return v_scale(v, scale)


def rotator_quat(pitch, yaw, roll):
    # UE TRotator<float>::Quaternion (scalar path).
    half = F(F(DD_PI / F(180.0)) / F(2.0))
    sp, cp = dd_sin(F(F(math.fmod(pitch, 360.0)) * half)), dd_cos(F(F(math.fmod(pitch, 360.0)) * half))
    sy, cy = dd_sin(F(F(math.fmod(yaw, 360.0)) * half)), dd_cos(F(F(math.fmod(yaw, 360.0)) * half))
    sr, cr = dd_sin(F(F(math.fmod(roll, 360.0)) * half)), dd_cos(F(F(math.fmod(roll, 360.0)) * half))
    return (F(F(F(cr * sp) * sy) - F(F(sr * cp) * cy)),
            F(F(F(-cr * sp) * cy) - F(F(sr * cp) * sy)),
            F(F(F(cr * cp) * sy) - F(F(sr * sp) * cy)),
            F(F(F(cr * cp) * cy) + F(F(sr * sp) * sy)))


def clamp_int(value, minimum, maximum):
    return minimum if value < minimum else (value if value < maximum else maximum)


def pack_channel(value):
    clamped = F(0.0) if value < 0.0 else (value if value < 1.0 else F(1.0))
    return int(F(F(clamped) * DD_COLOR_SCALE)) & 0xFF


def pack_color(color):
    with np.errstate(all="ignore"):
        return (pack_channel(color[0]) << 24) | (pack_channel(color[1]) << 16) | \
            (pack_channel(color[2]) << 8) | pack_channel(color[3])


class LineSink:
    def __init__(self):
        self.lines = []

    def add(self, start, end, color):
        self.lines.append((start, end, pack_color(color)))


def dd_transform_vector(rotation, scale, v):
    return q_rotate(rotation, v_mul(scale, v))


def add_sphere(out, location, radius, axis_rotator, world_rotate, world_scale, segments, hemi_x, hemi_y,
               hemi_z, color):
    increment = F(F(F(2.0) * DD_PI) / F(segments))
    ux = F(0.0)
    sin_x0, cos_x0 = dd_sin(ux), dd_cos(ux)
    mask = (F(0.0) if hemi_x else F(1.0), F(0.0) if hemi_y else F(1.0), F(0.0) if hemi_z else F(1.0))
    for _ in range(segments):
        ux = F(ux + increment)
        sin_x1, cos_x1 = dd_sin(ux), dd_cos(ux)
        uy = F(0.0)
        sin_y0, cos_y0 = dd_sin(uy), dd_cos(uy)
        for _ in range(segments):
            uy = F(uy + increment)
            sin_y1, cos_y1 = dd_sin(uy), dd_cos(uy)
            a = (F(cos_x0 * cos_y0), sin_y0, F(sin_x0 * cos_y0))
            b = (F(cos_x1 * cos_y0), sin_y0, F(sin_x1 * cos_y0))
            c = (F(cos_x0 * cos_y1), sin_y1, F(sin_x0 * cos_y1))
            a = q_rotate(axis_rotator, v_mul(v_lerp_mask(a, mask), radius))
            b = q_rotate(axis_rotator, v_mul(v_lerp_mask(b, mask), radius))
            c = q_rotate(axis_rotator, v_mul(v_lerp_mask(c, mask), radius))
            p0 = v_add(location, dd_transform_vector(world_rotate, world_scale, a))
            p1 = v_add(location, dd_transform_vector(world_rotate, world_scale, b))
            p2 = v_add(location, dd_transform_vector(world_rotate, world_scale, c))
            out.add(p0, p1, color)
            out.add(p0, p2, color)
            sin_y0, cos_y0 = sin_y1, cos_y1
        sin_x0, cos_x0 = sin_x1, cos_x1


def add_box(out, location, rotation, extents, world_rotate, world_scale, color):
    ex, ey, ez = extents
    signs = ((1, 1, 1), (-1, 1, 1), (-1, -1, 1), (1, -1, 1), (1, 1, -1), (-1, 1, -1), (-1, -1, -1), (1, -1, -1))
    points = []
    for sx, sy, sz in signs:
        corner = (ex if sx > 0 else F(-ex), ey if sy > 0 else F(-ey), ez if sz > 0 else F(-ez))
        points.append(v_add(location, dd_transform_vector(world_rotate, world_scale, q_rotate(rotation, corner))))
    for first, second in ((0, 1), (1, 2), (2, 3), (3, 0), (4, 5), (5, 6), (6, 7), (7, 4), (0, 4), (1, 5),
                          (2, 6), (3, 7)):
        out.add(points[first], points[second], color)


def add_circle(out, location, x_axis, y_axis, scale, segments, color):
    x = v_scale(x_axis, scale)
    y = v_scale(y_axis, scale)
    step = F(F(F(2.0) * DD_PI) / F(segments))
    u = F(0.0)
    last = v_add(v_add(location, v_scale(x, dd_cos(u))), v_scale(y, dd_sin(u)))
    for _ in range(segments):
        u = F(u + step)
        current = v_add(v_add(location, v_scale(x, dd_cos(u))), v_scale(y, dd_sin(u)))
        out.add(last, current, color)
        last = current


def add_rectangle(out, location, x_axis, y_axis, extents, segments_x, segments_y, color, unbounded):
    x_norm = safe_normal(x_axis)
    y_norm = safe_normal(y_axis)
    minimum = 2 if unbounded else 1
    count_x = clamp_int(segments_x, minimum, 16)
    count_y = clamp_int(segments_y, minimum, 16)
    start = v_sub(location, v_add(v_scale(x_norm, extents[0]), v_scale(y_norm, extents[1])))
    step_x = v_scale(x_norm, F(F(extents[0] * F(2.0)) / F(count_x)))
    step_y = v_scale(y_norm, F(F(extents[1] * F(2.0)) / F(count_y)))
    lower = 1 if unbounded else 0
    upper_x = max(count_x - 1, 1) if unbounded else count_x
    upper_y = max(count_y - 1, 1) if unbounded else count_y
    for index in range(lower, upper_x + 1):
        line_start = v_add(start, v_scale(step_x, F(index)))
        out.add(line_start, v_add(line_start, v_scale(step_y, F(count_y))), color)
    for index in range(lower, upper_y + 1):
        line_start = v_add(start, v_scale(step_y, F(index)))
        out.add(line_start, v_add(line_start, v_scale(step_x, F(count_x))), color)


def add_cylinder(out, location, rotation, height, radius, height_segments, radius_segments, color, hemi_x,
                 hemi_y, non_uniform_scale, center_vertically):
    if height_segments == 0 or radius_segments == 0:
        return
    height_vector = v_scale(DD_Z, height)
    half_offset = v_scale(height_vector, F(0.5)) if center_vertically else DD_ZERO
    axis_step = v_div(v_scale(DD_Z, height), F(height_segments))
    mask = (F(1.0) if hemi_x else F(0.0), F(1.0) if hemi_y else F(0.0), F(0.0))
    rotation_angle = F(0.0)
    last_normal = v_add(v_scale(DD_Y, dd_cos(rotation_angle)), v_scale(DD_X, dd_sin(rotation_angle)))

    def point(v):
        return v_add(location, q_rotate(rotation, v_mul(v, non_uniform_scale)))

    for index in range(1, radius_segments + 1):
        rotation_angle = F(F(F(F(2.0) * DD_PI) / F(radius_segments)) * F(index))
        current_normal = v_add(v_scale(DD_Y, dd_cos(rotation_angle)), v_scale(DD_X, dd_sin(rotation_angle)))
        current_normal = v_lerp_mask(current_normal, mask)
        last_bottom = v_sub(v_scale(last_normal, radius), half_offset)
        current_bottom = v_sub(v_scale(current_normal, radius), half_offset)
        current_top = v_sub(v_add(v_scale(current_normal, radius), height_vector), half_offset)
        out.add(point(current_bottom), point(current_top), color)
        out.add(point(last_bottom), point(current_bottom), color)
        for height_index in range(1, height_segments + 1):
            ring = v_scale(axis_step, F(height_index))
            out.add(point(v_add(last_bottom, ring)), point(v_add(current_bottom, ring)), color)
        last_normal = current_normal


def add_cone(out, location, rotation, height, radius_top, radius_bottom, height_segments, radius_segments,
             color, non_uniform_scale, center_vertically):
    height_count = clamp_int(height_segments, 2, 32)
    radius_count = clamp_int(radius_segments, 3, 32)
    height_vector = v_scale(DD_Z, height)
    half_offset = v_scale(height_vector, F(0.5)) if center_vertically else DD_ZERO
    axis_step = v_div(v_scale(DD_Z, height), F(height_count - 1))
    step_alpha = F(F(1.0) / F(height_count - 1))
    rotation_angle = F(0.0)
    last_normal = v_add(v_scale(DD_Y, dd_cos(rotation_angle)), v_scale(DD_X, dd_sin(rotation_angle)))

    def point(v):
        return v_add(location, q_rotate(rotation, v_mul(v, non_uniform_scale)))

    for index in range(1, radius_count + 1):
        rotation_angle = F(F(F(F(2.0) * DD_PI) / F(radius_count)) * F(index))
        current_normal = v_add(v_scale(DD_Y, dd_cos(rotation_angle)), v_scale(DD_X, dd_sin(rotation_angle)))
        current_bottom = v_sub(v_scale(current_normal, radius_bottom), half_offset)
        current_top = v_sub(v_add(v_scale(current_normal, radius_top), height_vector), half_offset)
        out.add(point(current_bottom), point(current_top), color)
        for height_index in range(height_count):
            alpha = F(step_alpha * F(height_index))
            ring_radius = F(radius_bottom + F(alpha * F(radius_top - radius_bottom)))
            ring_offset = v_scale(axis_step, F(height_index))
            last_ring = v_sub(v_add(v_scale(last_normal, ring_radius), ring_offset), half_offset)
            current_ring = v_sub(v_add(v_scale(current_normal, ring_radius), ring_offset), half_offset)
            out.add(point(last_ring), point(current_ring), color)
        last_normal = current_normal


def add_torus(out, location, axis, major_radius, minor_radius, major_segments, minor_segments, color):
    minor_count = clamp_int(minor_segments, 3, 32)
    major_count = clamp_int(major_segments, 3, 32)
    axis_norm = safe_normal(axis)
    axis_rotation = find_between_normals(DD_Z, axis_norm)
    tangent_x = q_rotate(axis_rotation, DD_X)
    tangent_y = q_rotate(axis_rotation, DD_Y)
    major_delta = F(F(F(2.0) * DD_PI) / F(major_count))
    minor_delta = F(F(F(2.0) * DD_PI) / F(minor_count))
    current_major = F(0.0)
    previous_major = v_add(v_scale(tangent_x, dd_cos(current_major)), v_scale(tangent_y, dd_sin(current_major)))
    for _ in range(major_count):
        current_major = F(current_major + major_delta)
        major_normal = v_add(v_scale(tangent_x, dd_cos(current_major)), v_scale(tangent_y, dd_sin(current_major)))
        current_minor = F(0.0)
        previous_minor = v_add(v_scale(major_normal, dd_cos(current_minor)), v_scale(axis_norm, dd_sin(current_minor)))
        for _ in range(minor_count):
            current_minor = F(current_minor + minor_delta)
            minor_normal = v_add(v_scale(major_normal, dd_cos(current_minor)),
                                 v_scale(axis_norm, dd_sin(current_minor)))
            ring_point = v_add(v_add(location, v_scale(major_normal, major_radius)),
                               v_scale(minor_normal, minor_radius))
            out.add(v_add(v_add(location, v_scale(major_normal, major_radius)),
                          v_scale(previous_minor, minor_radius)), ring_point, color)
            previous_major_minor = v_add(v_scale(previous_major, dd_cos(current_minor)),
                                         v_scale(axis_norm, dd_sin(current_minor)))
            out.add(v_add(v_add(location, v_scale(previous_major, major_radius)),
                          v_scale(previous_major_minor, minor_radius)), ring_point, color)
            previous_minor = minor_normal
        previous_major = major_normal


def add_coordinate_system(out, location, rotation, scale):
    out.add(location, v_add(location, q_rotate(rotation, (F(scale), F(0.0), F(0.0)))), DD_RED)
    out.add(location, v_add(location, q_rotate(rotation, (F(0.0), F(scale), F(0.0)))), DD_GREEN)
    out.add(location, v_add(location, q_rotate(rotation, (F(0.0), F(0.0), F(scale)))), DD_BLUE)


def add_grid2d(out, center, rotation, extents, cells_x, cells_y, color):
    corner = v_sub(center, q_rotate(rotation, (extents[0], extents[1], F(0.0))))
    x_length = q_rotate(rotation, (F(extents[0] * F(2.0)), F(0.0), F(0.0)))
    y_length = q_rotate(rotation, (F(0.0), F(extents[1] * F(2.0)), F(0.0)))
    x_delta = v_div(x_length, F(cells_x))
    y_delta = v_div(y_length, F(cells_y))
    for x in range(cells_x + 1):
        x_offset = v_scale(x_delta, F(x))
        for y in range(cells_y + 1):
            y_offset = v_scale(y_delta, F(y))
            out.add(v_add(corner, x_offset), v_add(v_add(corner, x_offset), y_length), color)
            out.add(v_add(corner, y_offset), v_add(v_add(corner, y_offset), x_length), color)


def add_grid3d(out, center, rotation, extents, cells_x, cells_y, cells_z, color):
    corner = v_sub(center, q_rotate(rotation, extents))
    x_length = q_rotate(rotation, (F(extents[0] * F(2.0)), F(0.0), F(0.0)))
    y_length = q_rotate(rotation, (F(0.0), F(extents[1] * F(2.0)), F(0.0)))
    z_length = q_rotate(rotation, (F(0.0), F(0.0), F(extents[2] * F(2.0))))
    x_delta = v_div(x_length, F(cells_x))
    y_delta = v_div(y_length, F(cells_y))
    z_delta = v_div(z_length, F(cells_z))
    for x in range(cells_x + 1):
        x_offset = v_scale(x_delta, F(x))
        for y in range(cells_y + 1):
            y_offset = v_scale(y_delta, F(y))
            for z in range(cells_z + 1):
                z_offset = v_scale(z_delta, F(z))
                out.add(v_add(v_add(corner, z_offset), x_offset),
                        v_add(v_add(v_add(corner, z_offset), x_offset), y_length), color)
                out.add(v_add(v_add(corner, z_offset), y_offset),
                        v_add(v_add(v_add(corner, z_offset), y_offset), x_length), color)
                out.add(v_add(v_add(corner, x_offset), y_offset),
                        v_add(v_add(v_add(corner, x_offset), y_offset), z_length), color)
                out.add(v_add(v_add(corner, x_offset), z_offset),
                        v_add(v_add(v_add(corner, x_offset), z_offset), y_length), color)


# Immediate functions: input kinds in VM component order (after Execute) and UE VM clamps
# (NiagaraDataInterfaceDebugDraw.cpp 1482-2287).
DD_KIND_COMPONENTS = {"float": 1, "vec2": 2, "vec3": 3, "color": 4, "quat": 4, "int": 1, "bool": 1}
DD_IMMEDIATE_INPUTS = {
    "DrawLine": ("vec3", "vec3", "color"),
    "DrawRectangle": ("vec3", "vec3", "vec3", "vec2", "int", "int", "color", "bool"),
    "DrawCircle": ("vec3", "vec3", "vec3", "float", "int", "color"),
    "DrawBox": ("vec3", "quat", "vec3", "color"),
    "DrawSphere": ("vec3", "float", "int", "color"),
    "DrawCylinder": ("vec3", "vec3", "float", "float", "int", "int", "color"),
    "DrawCone": ("vec3", "vec3", "float", "float", "float", "int", "int", "color"),
    "DrawTorus": ("vec3", "vec3", "float", "float", "int", "int", "color"),
    "DrawCoordinateSystem": ("vec3", "quat", "float"),
    "DrawGrid2D": ("vec3", "quat", "vec2", "int", "int", "color"),
    "DrawGrid3D": ("vec3", "quat", "vec3", "int", "int", "int", "color"),
}


def immediate_lines(function, args):
    out = LineSink()
    if function == "DrawLine":
        start, end, color = args
        out.add(start, end, color)
    elif function == "DrawRectangle":
        center, x_axis, y_axis, extents, nx, ny, color, unbounded = args
        add_rectangle(out, center, x_axis, y_axis, extents, clamp_int(nx, 1, 16), clamp_int(ny, 1, 16), color,
                      unbounded)
    elif function == "DrawCircle":
        center, x_axis, y_axis, radius, segments, color = args
        add_circle(out, center, x_axis, y_axis, radius, clamp_int(segments, 4, 16), color)
    elif function == "DrawBox":
        center, rotation, extents, color = args
        add_box(out, center, rotation, extents, DD_IDENTITY, DD_ONE, color)
    elif function == "DrawSphere":
        center, radius, segments, color = args
        add_sphere(out, center, (radius, radius, radius), DD_IDENTITY, DD_IDENTITY, DD_ONE,
                   clamp_int(segments, 4, 16), True, True, True, color)
    elif function == "DrawCylinder":
        center, axis, height, radius, height_segments, radius_segments, color = args
        add_cylinder(out, center, find_between_normals(DD_Z, axis), height, radius, height_segments,
                     radius_segments, color, False, False, DD_ONE, True)
    elif function == "DrawCone":
        center, axis, height, radius_top, radius_bottom, height_segments, radius_segments, color = args
        add_cone(out, center, find_between_vectors(DD_Z, axis), height, radius_top, radius_bottom,
                 height_segments, radius_segments, color, DD_ONE, True)
    elif function == "DrawTorus":
        center, axis, major, minor, major_segments, minor_segments, color = args
        add_torus(out, center, axis, major, minor, major_segments, minor_segments, color)
    elif function == "DrawCoordinateSystem":
        location, rotation, scale = args
        add_coordinate_system(out, location, rotation, scale)
    elif function == "DrawGrid2D":
        center, rotation, extents, cells_x, cells_y, color = args
        if cells_x > 0 and cells_y > 0:
            add_grid2d(out, center, rotation, extents, cells_x, cells_y, color)
    elif function == "DrawGrid3D":
        center, rotation, extents, cells_x, cells_y, cells_z, color = args
        if cells_x > 0 and cells_y > 0 and cells_z > 0:
            add_grid3d(out, center, rotation, extents, cells_x, cells_y, cells_z, color)
    return out.lines


def fv(*values):
    return tuple(F(value) for value in values)


def axis_angle(axis, degrees):
    half = F(F(0.5) * F(F(degrees) * F(DD_PI / F(180.0))))
    s, c = dd_sin(half), dd_cos(half)
    return (F(s * F(axis[0])), F(s * F(axis[1])), F(s * F(axis[2])), c)


NAN = float("nan")
TILTED = fv(0.0, 0.6, 0.8)
ROTATED = axis_angle((0.0, 0.0, 1.0), 30.0)
TILTED_ROTATION = q_normalize(fv(0.2, -0.3, 0.1, 0.9))

# (case name, function, inputs after Execute). Defaults are the signature defaults (9.19.2);
# the rest cover the VM clamps and edge cases listed in 9.19.11.
DD_IMMEDIATE_CASES = (
    ("LineDefault", "DrawLine", (DD_ZERO, DD_ZERO, DD_WHITE)),
    ("LineColorClamp", "DrawLine", (fv(1.0, 2.0, 3.0), fv(-4.0, 5.5, 6.25), fv(-1.0, 2.0, NAN, 0.5))),
    ("RectangleDefault", "DrawRectangle", (DD_ZERO, DD_X, DD_Y, fv(10.0, 10.0), 1, 1, DD_WHITE, False)),
    ("RectangleZeroSegments", "DrawRectangle", (fv(5.0, -2.0, 1.0), fv(2.0, 0.0, 0.0), fv(0.0, 0.0, 3.0),
                                                fv(4.0, 6.0), 0, 3, DD_GREEN, False)),
    ("RectangleUnboundedOne", "DrawRectangle", (DD_ZERO, DD_X, DD_Y, fv(10.0, 10.0), 1, 1, DD_WHITE, True)),
    ("RectangleTooMany", "DrawRectangle", (DD_ZERO, DD_X, DD_Y, fv(8.0, 2.0), 17, 2, DD_WHITE, False)),
    ("CircleDefault", "DrawCircle", (DD_ZERO, DD_X, DD_Y, F(10.0), 6, DD_WHITE)),
    ("CircleThree", "DrawCircle", (fv(1.0, 2.0, 3.0), DD_X, DD_Z, F(4.0), 3, DD_RED)),
    ("CircleSeventeen", "DrawCircle", (DD_ZERO, DD_Y, DD_Z, F(2.5), 17, DD_WHITE)),
    ("BoxDefault", "DrawBox", (DD_ZERO, DD_IDENTITY, fv(10.0, 10.0, 10.0), DD_WHITE)),
    ("BoxRotated", "DrawBox", (fv(3.0, -7.0, 2.0), ROTATED, fv(4.0, 2.0, 1.0), DD_BLUE)),
    ("SphereDefault", "DrawSphere", (DD_ZERO, F(10.0), 6, DD_WHITE)),
    ("SphereThree", "DrawSphere", (fv(1.0, 1.0, 1.0), F(3.0), 3, DD_WHITE)),
    ("SphereSeventeen", "DrawSphere", (DD_ZERO, F(1.5), 17, DD_WHITE)),
    ("CylinderDefault", "DrawCylinder", (DD_ZERO, DD_Z, F(10.0), F(10.0), 1, 6, DD_WHITE)),
    ("CylinderTilted", "DrawCylinder", (fv(2.0, 0.0, -1.0), TILTED, F(6.0), F(2.0), 2, 5, DD_GREEN)),
    ("CylinderNoHeightSegments", "DrawCylinder", (DD_ZERO, DD_Z, F(10.0), F(10.0), 0, 6, DD_WHITE)),
    ("CylinderNoRadiusSegments", "DrawCylinder", (DD_ZERO, DD_Z, F(10.0), F(10.0), 1, 0, DD_WHITE)),
    ("CylinderNegativeRadiusSegments", "DrawCylinder", (DD_ZERO, DD_Z, F(10.0), F(10.0), 1, -2, DD_WHITE)),
    ("CylinderNegativeHeightSegments", "DrawCylinder", (DD_ZERO, DD_Z, F(10.0), F(10.0), -1, 6, DD_WHITE)),
    ("ConeDefault", "DrawCone", (DD_ZERO, DD_Z, F(10.0), F(0.0), F(10.0), 1, 6, DD_WHITE)),
    ("ConeTwoRadiusSegments", "DrawCone", (fv(0.0, 0.0, 5.0), TILTED, F(4.0), F(1.0), F(3.0), 3, 2, DD_RED)),
    ("ConeDown", "DrawCone", (DD_ZERO, fv(0.0, 0.0, -2.0), F(8.0), F(2.0), F(0.0), 2, 4, DD_WHITE)),
    ("TorusDefault", "DrawTorus", (DD_ZERO, DD_Z, F(100.0), F(25.0), 12, 6, DD_WHITE)),
    ("TorusTwo", "DrawTorus", (fv(1.0, 2.0, 3.0), TILTED, F(10.0), F(2.0), 2, 2, DD_BLUE)),
    ("TorusThirtyThree", "DrawTorus", (DD_ZERO, fv(2.0, 0.0, 0.0), F(5.0), F(1.0), 33, 3, DD_WHITE)),
    ("CoordinateSystemDefault", "DrawCoordinateSystem", (DD_ZERO, DD_IDENTITY, F(1.0))),
    ("CoordinateSystemRotated", "DrawCoordinateSystem", (fv(4.0, 5.0, 6.0), TILTED_ROTATION, F(20.0))),
    ("Grid2DDefault", "DrawGrid2D", (DD_ZERO, DD_IDENTITY, fv(10.0, 10.0), 1, 1, DD_WHITE)),
    ("Grid2DOverlap", "DrawGrid2D", (fv(1.0, 0.0, 0.0), ROTATED, fv(6.0, 3.0), 2, 3, DD_GREEN)),
    ("Grid2DNoCells", "DrawGrid2D", (DD_ZERO, DD_IDENTITY, fv(10.0, 10.0), 0, 1, DD_WHITE)),
    ("Grid3DDefault", "DrawGrid3D", (DD_ZERO, DD_IDENTITY, fv(10.0, 10.0, 10.0), 1, 1, 1, DD_WHITE)),
    ("Grid3DOverlap", "DrawGrid3D", (DD_ZERO, TILTED_ROTATION, fv(3.0, 2.0, 1.0), 1, 2, 1, DD_WHITE)),
    ("Grid3DNoCells", "DrawGrid3D", (DD_ZERO, DD_IDENTITY, fv(10.0, 10.0, 10.0), 1, 1, 0, DD_WHITE)),
)

# Persistent shapes: tag kinds (9.19.7 type rules). Space and axis are enum int values.
DD_TAG_KINDS = ("float", "vec2", "vec3", "color", "quat", "int", "bool", "space", "axis")
SPACE_WORLD = 1
SPACE_LOCAL = 2
AXIS_X = 0
AXIS_Y = 1
AXIS_Z = 2


# Resolve-stage validity tags per persistent function (UE NiagaraDataInterfaceDebugDraw.cpp
# 1162-1396): a shape is kept only when one of these (name, kind) tags is set. The Draw* stage then
# has its own IsSet checks below. Cone looks up its Angle (parameter 4) as "Radius" in UE, as float.
DD_RESOLVE_VALID = {
    "DrawLinePersistent": (("StartLocation", "vec3"), ("EndLocation", "vec3")),
    "DrawRectanglePersistent": (("Center", "vec3"), ("Extents", "vec2")),
    "DrawCirclePersistent": (("Center", "vec3"), ("Radius", "float")),
    "DrawBoxPersistent": (("Center", "vec3"), ("Extents", "vec3")),
    "DrawSpherePersistent": (("Center", "vec3"), ("Radius", "float")),
    "DrawCylinderPersistent": (("Center", "vec3"), ("Radius", "float")),
    "DrawConePersistent": (("Center", "vec3"), ("Angle", "float")),
    "DrawTorusPersistent": (("Center", "vec3"), ("MajorRadius", "float"), ("MinorRadius", "float")),
    "DrawCoordinateSystemPersistent": (("Center", "vec3"),),
    "DrawGrid2DPersistent": (("Center", "vec3"),),
    "DrawGrid3DPersistent": (("Center", "vec3"),),
}


def persistent_lines(function, tags):
    """Persistent draw of a world-space emitter whose simulation transform is identity: every space
    change is identity, so the draw is the UE resolve validity check, then the UE Draw* default and
    tag reads plus Add*."""
    out = LineSink()
    if not any(name in tags and tags[name][0] == kind for name, kind in DD_RESOLVE_VALID[function]):
        return out.lines

    def get(name, default):
        return tags[name][1] if name in tags else default

    def has(name):
        return name in tags

    if function == "DrawLinePersistent":
        start = get("StartLocation", DD_ZERO)
        end = get("EndLocation", DD_ZERO)
        if start != end:
            out.add(start, end, get("Color", DD_RED))
    elif function == "DrawRectanglePersistent":
        extents = get("Extents", fv(10.0, 10.0))
        if (not has("HalfExtents")) or get("HalfExtents", False):
            extents = (F(extents[0] * F(0.5)), F(extents[1] * F(0.5)))
        if has("Extents"):
            add_rectangle(out, v_add(get("Center", DD_ZERO), get("Offset", DD_ZERO)), get("XAxis", DD_X),
                          get("YAxis", DD_Y), extents, get("NumXSegments", 1), get("NumYSegments", 1),
                          get("Color", DD_GREEN), get("UnboundedPlane", False))
    elif function == "DrawCirclePersistent":
        if has("Radius"):
            add_circle(out, v_add(get("Center", DD_ZERO), get("Offset", DD_ZERO)), get("XAxis", DD_X),
                       get("YAxis", DD_Y), get("Radius", F(10.0)), get("NumSegments", 1), get("Color", DD_GREEN))
    elif function == "DrawBoxPersistent":
        axis = get("RotationAxis", DD_Z)
        angle = get("RotationNormalizedAngle", F(0.0))
        half = F(F(0.5) * F(F(angle * F(360.0)) * F(DD_PI / F(180.0))))
        s, c = dd_sin(half), dd_cos(half)
        rotation = (F(s * axis[0]), F(s * axis[1]), F(s * axis[2]), c)
        extents = get("Extents", fv(10.0, 10.0, 10.0))
        if (not has("HalfExtents")) or get("HalfExtents", False):
            extents = v_div(extents, F(2.0))
        if has("Extents"):
            add_box(out, v_add(get("Center", DD_ZERO), get("Offset", DD_ZERO)), rotation, extents, DD_IDENTITY,
                    DD_ONE, get("Color", DD_GREEN))
    elif function == "DrawSpherePersistent":
        radius = get("Radius", F(1.0))
        radii = v_mul(get("NonUniform Scale", DD_ONE), (radius, radius, radius))
        rotation = q_mul(find_between_vectors(DD_X, get("Sphere Orientation Axis", DD_X)),
                         get("Additional Rotation", DD_IDENTITY))
        if has("Radius"):
            add_sphere(out, v_add(get("Center", DD_ZERO), get("Offset From Center", DD_ZERO)), radii, rotation,
                       DD_IDENTITY, DD_ONE, get("Num Segments", 36), get("Hemisphere X", True),
                       get("Hemisphere Y", True), get("Hemisphere Z", True), get("Color", DD_GREEN))
    elif function == "DrawCylinderPersistent":
        axis = get("Orientation Axis", AXIS_Z)
        rotation = rotator_quat(0.0, 90.0, -90.0) if axis == AXIS_X else (
            rotator_quat(0.0, 0.0, -90.0) if axis == AXIS_Y else DD_IDENTITY)
        height = get("Height", F(5.0))
        if get("IsHalfHeight", False):
            height = F(height * F(2.0))
        if has("Radius"):
            add_cylinder(out, v_add(get("Center", DD_ZERO), get("Offset", DD_ZERO)), rotation, height,
                         get("Radius", F(10.0)), get("Num Height Segments", 1), get("Num Radius Segments", 16),
                         get("Color", DD_GREEN), get("Hemisphere X", False), get("Hemisphere Y", False),
                         get("NonUniform Scale", DD_ONE), True)
    elif function == "DrawConePersistent":
        rotation = find_between_normals(DD_Z, get("Orientation Axis", DD_Z))
        length = get("Length", F(10.0))
        angle = get("Angle", F(25.0))
        radius = F(length * F(math.tan(float(F(angle * F(DD_PI / F(180.0)))))))
        if has("Length") or has("Angle"):
            add_cone(out, v_add(get("Center", DD_ZERO), get("Offset", DD_ZERO)), rotation, length, radius,
                     F(0.0), get("Num Height Segments", 1), get("Num Radius Segments", 16), get("Color", DD_GREEN),
                     get("NonUniform Scale", DD_ONE), False)
    elif function == "DrawTorusPersistent":
        # Segment tags are looked up as float (UE type mismatch): the int tags are never found.
        if has("MajorRadius") or has("MinorRadius"):
            add_torus(out, v_add(get("Center", DD_ZERO), get("Offset", DD_ZERO)),
                      q_rotate(DD_IDENTITY, get("Orientation Axis", DD_Z)), get("MajorRadius", F(25.0)),
                      get("MinorRadius", F(5.0)), 16, 8, get("Color", DD_GREEN))
    elif function == "DrawCoordinateSystemPersistent":
        if has("Scale"):
            add_coordinate_system(out, v_add(get("Center", DD_ZERO), get("Offset", DD_ZERO)),
                                  get("Rotation", DD_IDENTITY), get("Scale", F(1.0)))
    elif function == "DrawGrid2DPersistent":
        if has("Extents"):
            add_grid2d(out, v_add(get("Center", DD_ZERO), get("Offset", DD_ZERO)), get("Rotation", DD_IDENTITY),
                       get("Extents", fv(10.0, 10.0)), get("NumCellsX", 10), get("NumCellsY", 10),
                       get("Color", DD_GREEN))
    elif function == "DrawGrid3DPersistent":
        if has("Extents"):
            add_grid3d(out, v_add(get("Center", DD_ZERO), get("Offset", DD_ZERO)), get("Rotation", DD_IDENTITY),
                       get("Extents", fv(10.0, 10.0, 10.0)), get("NumCellsX", 10), get("NumCellsY", 10),
                       get("NumCellsZ", 10), get("Color", DD_GREEN))
    return out.lines


def tag(kind, value):
    return (kind, value)


# (case name, function, {param: (kind, value)}). "Full" sets every input; "Valid" sets only the tags
# the shape needs to resolve and draw so the UE draw defaults apply (9.19.7 table).
DD_PERSISTENT_CASES = (
    ("LineFull", "DrawLinePersistent", {
        "StartLocation": tag("vec3", fv(1.0, 2.0, 3.0)), "StartLocationCoordinateSpace": tag("space", SPACE_WORLD),
        "EndLocation": tag("vec3", fv(-4.0, 0.5, 9.0)), "EndLocationCoordinateSpace": tag("space", SPACE_WORLD),
        "Color": tag("color", fv(0.25, 0.5, 0.75, 1.0))}),
    ("LineValid", "DrawLinePersistent", {"EndLocation": tag("vec3", fv(0.0, 0.0, 7.0))}),
    ("LineSame", "DrawLinePersistent", {"StartLocation": tag("vec3", fv(1.0, 1.0, 1.0)),
                                        "EndLocation": tag("vec3", fv(1.0, 1.0, 1.0))}),
    ("RectangleFull", "DrawRectanglePersistent", {
        "Center": tag("vec3", fv(1.0, 2.0, 3.0)), "CenterCoordinateSpace": tag("space", SPACE_WORLD),
        "Offset": tag("vec3", fv(0.5, 0.0, 0.0)), "OffsetCoordinateSpace": tag("space", SPACE_WORLD),
        "Extents": tag("vec2", fv(8.0, 4.0)), "HalfExtents": tag("bool", False),
        "XAxis": tag("vec3", fv(0.0, 2.0, 0.0)), "YAxis": tag("vec3", fv(0.0, 0.0, 1.0)),
        "AxisVectorsCoordinateSpace": tag("space", SPACE_WORLD), "NumXSegments": tag("int", 3),
        "NumYSegments": tag("int", 2), "UnboundedPlane": tag("bool", False), "Color": tag("color", DD_BLUE)}),
    ("RectangleValid", "DrawRectanglePersistent", {"Extents": tag("vec2", fv(6.0, 6.0))}),
    ("CircleFull", "DrawCirclePersistent", {
        "Center": tag("vec3", fv(0.0, 1.0, 0.0)), "CenterCoordinateSpace": tag("space", SPACE_WORLD),
        "Offset": tag("vec3", fv(0.0, 0.0, 2.0)), "OffsetCoordinateSpace": tag("space", SPACE_WORLD),
        "Radius": tag("float", F(3.0)), "XAxis": tag("vec3", DD_Y), "YAxis": tag("vec3", DD_Z),
        "AxisVectorsCoordinateSpace": tag("space", SPACE_WORLD), "NumSegments": tag("int", 5),
        "Color": tag("color", DD_RED)}),
    ("CircleValid", "DrawCirclePersistent", {"Radius": tag("float", F(4.0))}),
    ("BoxFull", "DrawBoxPersistent", {
        "Center": tag("vec3", fv(1.0, 0.0, 0.0)), "CenterCoordinateSpace": tag("space", SPACE_WORLD),
        "Offset": tag("vec3", fv(0.0, 2.0, 0.0)), "OffsetCoordinateSpace": tag("space", SPACE_WORLD),
        "Extents": tag("vec3", fv(4.0, 6.0, 8.0)), "HalfExtents": tag("bool", True),
        "RotationAxis": tag("vec3", DD_Z), "RotationNormalizedAngle": tag("float", F(0.125)),
        "RotationCoordinateSpace": tag("space", SPACE_WORLD), "Color": tag("color", DD_WHITE)}),
    ("BoxValid", "DrawBoxPersistent", {"Extents": tag("vec3", fv(2.0, 2.0, 2.0))}),
    ("SphereFull", "DrawSpherePersistent", {
        "Center": tag("vec3", fv(0.0, 0.0, 5.0)), "Center Coordinate Space": tag("space", SPACE_WORLD),
        "Offset From Center": tag("vec3", fv(1.0, 0.0, 0.0)), "Offset Coordinate Space": tag("space", SPACE_WORLD),
        "Radius": tag("float", F(2.0)), "Radius Coordinate Space": tag("space", SPACE_WORLD),
        "Hemisphere X": tag("bool", True), "Hemisphere Y": tag("bool", False), "Hemisphere Z": tag("bool", True),
        "Sphere Orientation Axis": tag("vec3", fv(0.0, 0.0, 1.0)), "RotationCoordinateSpace": tag("space", SPACE_WORLD),
        "Additional Rotation": tag("quat", ROTATED), "NonUniform Scale": tag("vec3", fv(1.0, 2.0, 0.5)),
        "Num Segments": tag("int", 4), "Color": tag("color", DD_GREEN)}),
    ("SphereValid", "DrawSpherePersistent", {"Radius": tag("float", F(3.0))}),
    ("CylinderFull", "DrawCylinderPersistent", {
        "Center": tag("vec3", fv(2.0, 2.0, 0.0)), "CenterCoordinateSpace": tag("space", SPACE_WORLD),
        "Offset": tag("vec3", fv(0.0, 0.0, 1.0)), "OffsetCoordinateSpace": tag("space", SPACE_WORLD),
        "Radius": tag("float", F(3.0)), "Height": tag("float", F(4.0)), "IsHalfHeight": tag("bool", True),
        "Hemisphere X": tag("bool", True), "Hemisphere Y": tag("bool", False),
        "Orientation Axis": tag("axis", AXIS_X), "OrientationAxisCoordinateSpace": tag("space", SPACE_WORLD),
        "NonUniform Scale": tag("vec3", fv(1.0, 1.0, 2.0)), "Num Radius Segments": tag("int", 6),
        "Num Height Segments": tag("int", 2), "Color": tag("color", DD_RED)}),
    ("CylinderAxisY", "DrawCylinderPersistent", {"Radius": tag("float", F(2.0)),
                                                 "Orientation Axis": tag("axis", AXIS_Y),
                                                 "Num Radius Segments": tag("int", 4)}),
    ("CylinderValid", "DrawCylinderPersistent", {"Radius": tag("float", F(1.0))}),
    ("ConeFull", "DrawConePersistent", {
        "Center": tag("vec3", fv(0.0, 0.0, 1.0)), "CenterCoordinateSpace": tag("space", SPACE_WORLD),
        "Offset": tag("vec3", fv(1.0, 0.0, 0.0)), "OffsetCoordinateSpace": tag("space", SPACE_WORLD),
        "Angle": tag("float", F(30.0)), "Length": tag("float", F(6.0)), "Orientation Axis": tag("vec3", TILTED),
        "OrientationAxisCoordinateSpace": tag("space", SPACE_WORLD), "NonUniform Scale": tag("vec3", fv(2.0, 1.0, 1.0)),
        "Num Radius Segments": tag("int", 5), "Num Height Segments": tag("int", 3), "Color": tag("color", DD_BLUE)}),
    ("ConeValid", "DrawConePersistent", {"Angle": tag("float", F(45.0))}),
    ("TorusFull", "DrawTorusPersistent", {
        "Center": tag("vec3", fv(0.0, 3.0, 0.0)), "CenterCoordinateSpace": tag("space", SPACE_WORLD),
        "Offset": tag("vec3", fv(0.0, 0.0, 0.0)), "OffsetCoordinateSpace": tag("space", SPACE_WORLD),
        "MajorRadius": tag("float", F(10.0)), "MinorRadius": tag("float", F(2.0)),
        "Orientation Axis": tag("vec3", DD_X), "OrientationAxisCoordinateSpace": tag("space", SPACE_WORLD),
        "NonUniform Scale": tag("vec3", fv(3.0, 3.0, 3.0)), "MajorRadiusSegments": tag("int", 4),
        "MinorRadiusSegments": tag("int", 3), "Color": tag("color", DD_WHITE)}),
    ("TorusValid", "DrawTorusPersistent", {"MinorRadius": tag("float", F(1.0))}),
    ("CoordinateSystemFull", "DrawCoordinateSystemPersistent", {
        "Center": tag("vec3", fv(1.0, 2.0, 3.0)), "CenterCoordinateSpace": tag("space", SPACE_WORLD),
        "Offset": tag("vec3", fv(1.0, 0.0, 0.0)), "OffsetCoordinateSpace": tag("space", SPACE_WORLD),
        "Rotation": tag("quat", TILTED_ROTATION), "RotationCoordinateSpace": tag("space", SPACE_WORLD),
        "Scale": tag("float", F(5.0))}),
    ("CoordinateSystemCenterOnly", "DrawCoordinateSystemPersistent", {"Center": tag("vec3", fv(1.0, 1.0, 1.0))}),
    ("Grid2DFull", "DrawGrid2DPersistent", {
        "Center": tag("vec3", fv(0.0, 0.0, 2.0)), "CenterCoordinateSpace": tag("space", SPACE_WORLD),
        "Offset": tag("vec3", fv(1.0, 0.0, 0.0)), "OffsetCoordinateSpace": tag("space", SPACE_WORLD),
        "Rotation": tag("quat", ROTATED), "RotationCoordinateSpace": tag("space", SPACE_WORLD),
        "Extents": tag("vec2", fv(4.0, 2.0)), "NumCellsX": tag("int", 2), "NumCellsY": tag("int", 1),
        "Color": tag("color", DD_RED)}),
    # Grid2D needs Center to resolve (UE validity) and Extents to draw.
    ("Grid2DValid", "DrawGrid2DPersistent", {"Center": tag("vec3", fv(0.0, 0.0, 1.0)),
                                             "Extents": tag("vec2", fv(5.0, 5.0))}),
    ("Grid2DExtentsOnly", "DrawGrid2DPersistent", {"Extents": tag("vec2", fv(5.0, 5.0))}),
    ("Grid3DFull", "DrawGrid3DPersistent", {
        "Center": tag("vec3", fv(0.0, 0.0, 0.0)), "CenterCoordinateSpace": tag("space", SPACE_WORLD),
        "Offset": tag("vec3", fv(0.0, 1.0, 0.0)), "OffsetCoordinateSpace": tag("space", SPACE_WORLD),
        "Rotation": tag("quat", TILTED_ROTATION), "RotationCoordinateSpace": tag("space", SPACE_WORLD),
        "Extents": tag("vec3", fv(2.0, 3.0, 4.0)), "NumCellsX": tag("int", 1), "NumCellsY": tag("int", 2),
        "NumCellsZ": tag("int", 1), "Color": tag("color", DD_BLUE)}),
    ("Grid3DCenterOnly", "DrawGrid3DPersistent", {"Center": tag("vec3", fv(0.0, 0.0, 1.0))}),
)


def component_bits(kind, value):
    if kind in ("int", "space", "axis"):
        return [int(value) & UINT32_MASK]
    if kind == "bool":
        return [(DD_VM_TRUE if value else DD_VM_FALSE) & UINT32_MASK]
    if kind == "float":
        return [bits(value)]
    return [bits(component) for component in value]


# Large cases (sphere 36 segments, 32 segment torus) keep only their first lines in the header;
# the test still checks the full count and these leading lines.
DD_MAX_STORED_LINES = 96


def line_rows(lines):
    rows = []
    for start, end, color in lines[:DD_MAX_STORED_LINES]:
        rows.append("    {%s, 0x%08Xu}," % (hex_bits(list(start) + list(end)), color))
    return rows


def debug_draw_header():
    lines_rows = []
    immediate_rows = []
    max_inputs = 0
    with np.errstate(all="ignore"):
        for name, function, args in DD_IMMEDIATE_CASES:
            kinds = ("bool",) + DD_IMMEDIATE_INPUTS[function]
            values = (True,) + tuple(args)
            assert len(kinds) == len(values), name
            inputs = []
            float_mask = 0
            for kind, value in zip(kinds, values):
                for component in component_bits(kind, value):
                    if kind not in ("int", "bool"):
                        float_mask |= 1 << len(inputs)
                    inputs.append(component)
            max_inputs = max(max_inputs, len(inputs))
            lines = immediate_lines(function, args)
            immediate_rows.append((name, function, inputs, float_mask, len(lines_rows), len(lines),
                                   min(len(lines), DD_MAX_STORED_LINES)))
            lines_rows += line_rows(lines)

        tag_rows = []
        persistent_rows = []
        for name, function, tags in DD_PERSISTENT_CASES:
            first_tag = len(tag_rows)
            for param, (kind, value) in tags.items():
                components = component_bits(kind, value)
                if kind == "bool":
                    components = [UINT32_MASK if value else 0]
                padded = components + [0] * (4 - len(components))
                tag_rows.append("    {\"%s\", TagKind::%s, %d, {%s}},"
                                % (param, kind.capitalize(), len(components),
                                   ", ".join("0x%08Xu" % component for component in padded)))
            lines = persistent_lines(function, tags)
            persistent_rows.append((name, function, first_tag, len(tags), len(lines_rows), len(lines),
                                    min(len(lines), DD_MAX_STORED_LINES)))
            lines_rows += line_rows(lines)

    out = [
        "#pragma once",
        "",
        "#include <Base/Types.h>",
        "#include <Core/Text/StringView.h>",
        "",
        "// clang-format off",
        "// Generated by Tools/PlumeUeGraphImport/port_goldens.py --debug-draw. Do not edit.",
        "// UE 5.8 Niagara DebugDraw 도형 선(NiagaraDataInterfaceDebugDraw.cpp 41–425·640–1078)을 float32로",
        "// 옮긴 모의의 비트다(Docs/Design/Plume/09-DataPorts/09.19-Pu8g2DebugDrawPort.ko.md 9.19.11절).",
        "// 선은 시작 xyz·끝 xyz float 비트와 묶은 색(RGBA 8비트)이다.",
        "namespace rocks::plume_debug_draw_goldens {",
        "",
        "inline constexpr uint32 LineComponents = 7;",
        "inline constexpr uint32 MaxImmediateInputs = %d;" % max_inputs,
        "inline constexpr uint32 LineCount = %d;" % len(lines_rows),
        "// 한 경우가 헤더에 두는 선 수 상한이다(큰 도형은 선 수 전체와 앞 선들만 본다).",
        "inline constexpr uint32 MaxStoredLines = %d;" % DD_MAX_STORED_LINES,
        "",
        "// 즉시 함수 한 행이다(입력은 Execute부터 VM 성분 차례, floatMask bit i가 서면 성분 i는 float).",
        "struct ImmediateCase {",
        "    StringView name;",
        "    StringView function;",
        "    uint32 inputCount;",
        "    uint32 floatMask;",
        "    uint32 inputs[MaxImmediateInputs];",
        "    uint32 firstLine;",
        "    uint32 lineCount;",
        "    uint32 storedLines;",
        "};",
        "",
        "// 지속 도형 태그 값의 종류다(space·axis는 enum 값, bool은 4 byte −1·0).",
        "enum class TagKind : uint32 { Float, Vec2, Vec3, Color, Quat, Int, Bool, Space, Axis };",
        "",
        "struct PersistentTag {",
        "    StringView param;",
        "    TagKind kind;",
        "    uint32 componentCount;",
        "    uint32 value[4];",
        "};",
        "",
        "// 지속 도형 하나다(월드 이미터, 시뮬레이션 변환 단위 — 공간 바꾸기가 단위다).",
        "struct PersistentCase {",
        "    StringView name;",
        "    StringView function;",
        "    uint32 firstTag;",
        "    uint32 tagCount;",
        "    uint32 firstLine;",
        "    uint32 lineCount;",
        "    uint32 storedLines;",
        "};",
        "",
        "inline constexpr ImmediateCase ImmediateCases[] = {",
    ]
    for name, function, inputs, mask, first, count, stored in immediate_rows:
        out.append("    {\"%s\", \"%s\", %d, 0x%08Xu, {%s}, %d, %d, %d}," % (
            name, function, len(inputs), mask, ", ".join("0x%08Xu" % value for value in inputs), first, count,
            stored))
    out += ["};", "", "inline constexpr PersistentTag PersistentTags[] = {"]
    out += tag_rows
    out += ["};", "", "inline constexpr PersistentCase PersistentCases[] = {"]
    for name, function, first_tag, tag_count, first, count, stored in persistent_rows:
        out.append("    {\"%s\", \"%s\", %d, %d, %d, %d, %d}," % (name, function, first_tag, tag_count, first,
                                                                 count, stored))
    out += ["};", "", "inline constexpr uint32 Lines[LineCount][LineComponents] = {"]
    out += lines_rows
    out += ["};", "", "} // namespace rocks::plume_debug_draw_goldens", "// clang-format on", ""]
    return "\n".join(out)


# ---------------------------------------------------------------------------------------------
# Weighted alias table (UE FWeightedRandomSampler::Initialize, WeightedRandomSampler.cpp).

ALIAS_MAX = 8

# Weight lists: one entry, all zero (uniform), one zero, a large spread, equal values, a mixed list
# and the full width. The empty list is checked in C++ (no table).
ALIAS_CASES = (
    (5.0,),
    (0.0, 0.0, 0.0),
    (2.0, 0.0, 1.0, 3.0),
    (1.0e-6, 1.0e6, 1.0),
    (1.0, 1.0, 1.0, 1.0),
    (0.1, 0.0, 3.7, 1.2, 0.5, 2.25, 0.75),
    (0.3, 1.9, 0.05, 4.4, 2.0, 0.0, 7.25, 1.1),
)


def alias_table(weights):
    """UE Initialize in float32: total in index order, scale N / total, stacks walked from the end."""
    weights = [F(weight) for weight in weights]
    total = F(0.0)
    for weight in weights:
        total = F(total + weight)
    count = len(weights)
    scale = F(F(count) / total) if total != F(0.0) else F(0.0)
    scaled = list(weights)
    small = []
    large = []
    for index in range(count - 1, -1, -1):
        scaled[index] = F(scaled[index] * scale)
        (small if scaled[index] < F(1.0) else large).append(index)
    probabilities = [F(0.0)] * count
    aliases = [0] * count
    while small and large:
        small_index = small.pop()
        large_index = large.pop()
        probabilities[small_index] = scaled[small_index]
        aliases[small_index] = large_index
        scaled[large_index] = F(F(scaled[large_index] + scaled[small_index]) - F(1.0))
        (small if scaled[large_index] < F(1.0) else large).append(large_index)
    for index in large:
        probabilities[index] = F(1.0)
        aliases[index] = index
    for index in small:
        probabilities[index] = F(1.0)
        aliases[index] = index
    return probabilities, aliases, total


def alias_header():
    def padded(values, fill):
        return list(values) + [fill] * (ALIAS_MAX - len(values))

    out = [
        "#pragma once",
        "",
        "#include <Base/Types.h>",
        "",
        "// Generated by Tools/PlumeUeGraphImport/port_goldens.py --alias. Do not edit.",
        "// UE 5.8 FWeightedRandomSampler::Initialize(WeightedRandomSampler.cpp)를 float32로 옮긴 모의의",
        "// 비트다(Docs/Design/Plume/09-DataPorts/09.20.8-Pu8g3SampleTables.ko.md).",
        "// clang-format off",
        "namespace rocks::weighted_alias_table_goldens {",
        "",
        "inline constexpr uint32 MaxCount = %d;" % ALIAS_MAX,
        "",
        "// 가중치 수, 가중치·확률(float 비트), alias, 합(float 비트)이다. 남는 칸은 0이다.",
        "struct AliasCase {",
        "    uint32 count;",
        "    uint32 weights[MaxCount];",
        "    uint32 probabilities[MaxCount];",
        "    int32 aliases[MaxCount];",
        "    uint32 total;",
        "};",
        "",
        "inline constexpr AliasCase Cases[] = {",
    ]
    for weights in ALIAS_CASES:
        probabilities, aliases, total = alias_table(weights)
        out.append("    {%d, {%s}, {%s}, {%s}, 0x%08Xu}," % (
            len(weights), hex_bits(padded([F(weight) for weight in weights], F(0.0))),
            hex_bits(padded(probabilities, F(0.0))), ", ".join("%d" % alias for alias in padded(aliases, 0)),
            bits(total)))
    out += ["};", "", "} // namespace rocks::weighted_alias_table_goldens", "// clang-format on", ""]
    return "\n".join(out)


# ---------------------------------------------------------------------------------------------
# UV triangle lookup (UE FNiagaraUvQuadTree, NiagaraUvQuadTree.cpp, and the quadtree build and query
# helpers of NiagaraDataInterfaceStaticMeshUvMapping.cpp) in double like UE FVector2D, with the Plume
# fixes of 09.20.9: the visit passes the triangle number (UE passes the quadtree node index, one off
# after a skipped triangle), degenerate and non-finite triangles are skipped, and a box with zero width
# or height is tested without normalizing (UE's scale becomes infinite and every test passes).

UV_NODE_CAPACITY = 8
UV_MAX_DEPTH = 8
UV_DUPLICATE_THRESHOLD = 0.25
UV_DEGENERATE_AREA = 1.0e-8
UV_TOP_LEFT, UV_TOP_RIGHT, UV_BOTTOM_LEFT, UV_BOTTOM_RIGHT = 0, 1, 2, 3


def uv_center(low, high):
    return ((low[0] + high[0]) * 0.5, (low[1] + high[1]) * 0.5)


def uv_area(low, high):
    return (high[0] - low[0]) * (high[1] - low[1])


def uv_intersect(low, high, other_low, other_high):
    # UE FBox2D::Intersect: touching boxes intersect.
    if low[0] > other_high[0] or other_low[0] > high[0]:
        return False
    return not (low[1] > other_high[1] or other_low[1] > high[1])


class UvSubTree:
    def __init__(self, low, high):
        self.low = low
        self.high = high
        self.children = None
        self.contents = []


class UvQuadTree:
    def __init__(self):
        self.trees = [UvSubTree((0.0, 0.0), (1.0, 1.0))]
        self.nodes = []

    def quads(self, tree, low, high):
        if tree.children is None:
            return []
        center = uv_center(tree.low, tree.high)
        neg_x = low[0] <= center[0]
        neg_y = low[1] <= center[1]
        pos_x = high[0] >= center[0]
        pos_y = high[1] >= center[1]
        result = []
        if neg_x and neg_y:
            result.append(tree.children[UV_BOTTOM_LEFT])
        if pos_x and neg_y:
            result.append(tree.children[UV_BOTTOM_RIGHT])
        if neg_x and pos_y:
            result.append(tree.children[UV_TOP_LEFT])
        if pos_x and pos_y:
            result.append(tree.children[UV_TOP_RIGHT])
        return result

    def insert(self, triangle, low, high):
        self.nodes.append((low, high, triangle))
        self.insert_node(0, len(self.nodes) - 1, 0)

    def insert_node(self, tree_index, node_index, depth):
        tree = self.trees[tree_index]
        low, high, _ = self.nodes[node_index]
        quads = self.quads(tree, low, high)
        if not quads:
            if depth >= UV_MAX_DEPTH or len(tree.contents) < UV_NODE_CAPACITY:
                tree.contents.append(node_index)
            else:
                self.split(tree_index)
                self.insert_node(tree_index, node_index, depth)
        elif len(quads) == 1:
            self.insert_node(quads[0], node_index, depth + 1)
        elif uv_area(low, high) / uv_area(tree.low, tree.high) > UV_DUPLICATE_THRESHOLD:
            tree.contents.append(node_index)
        else:
            for quad in quads:
                self.insert_node(quad, node_index, depth + 1)

    def split(self, tree_index):
        parent = self.trees[tree_index]
        extent = ((parent.high[0] - parent.low[0]) * 0.5, (parent.high[1] - parent.low[1]) * 0.5)
        c = uv_center(parent.low, parent.high)
        top_middle = (c[0], c[1] + extent[1])
        middle_left = (c[0] - extent[0], c[1])
        middle_right = (c[0] + extent[0], c[1])
        bottom_middle = (c[0], c[1] - extent[1])
        areas = ((middle_left, top_middle), (c, parent.high), (parent.low, c), (bottom_middle, middle_right))
        parent.children = []
        for low, high in areas:
            self.trees.append(UvSubTree(low, high))
            parent.children.append(len(self.trees) - 1)
        large = []
        for content in parent.contents:
            low, high, _ = self.nodes[content]
            quads = self.quads(parent, low, high)
            if len(quads) == 1:
                self.trees[quads[0]].contents.append(content)
                continue
            overlap_low = (max(low[0], parent.low[0]), max(low[1], parent.low[1]))
            overlap_high = (min(high[0], parent.high[0]), min(high[1], parent.high[1]))
            overlap_high = (max(overlap_low[0], overlap_high[0]), max(overlap_low[1], overlap_high[1]))
            if uv_area(overlap_low, overlap_high) / uv_area(parent.low, parent.high) > UV_DUPLICATE_THRESHOLD:
                large.append(content)
            else:
                for quad in quads:
                    self.trees[quad].contents.append(content)
        parent.contents = large

    def visit(self, low, high, func, tree_index=0):
        tree = self.trees[tree_index]
        for content in tree.contents:
            node_low, node_high, triangle = self.nodes[content]
            if uv_intersect(low, high, node_low, node_high) and not func(triangle):
                return False
        for quad in self.quads(tree, low, high):
            if not self.visit(low, high, func, quad):
                return False
        return True


def uv_barycentric(p, a, b, c):
    # UE FMath::GetBaryCentric2D.
    u = ((b[1] - c[1]) * (p[0] - c[0]) + (c[0] - b[0]) * (p[1] - c[1])) / \
        ((b[1] - c[1]) * (a[0] - c[0]) + (c[0] - b[0]) * (a[1] - c[1]))
    v = ((c[1] - a[1]) * (p[0] - c[0]) + (a[0] - c[0]) * (p[1] - c[1])) / \
        ((b[1] - c[1]) * (a[0] - c[0]) + (c[0] - b[0]) * (a[1] - c[1]))
    return (u, v, 1.0 - u - v)


def uv_build(triangles):
    tree = UvQuadTree()
    for triangle, corners in enumerate(triangles):
        if not all(math.isfinite(value) for corner in corners for value in corner):
            continue
        first = (corners[1][0] - corners[0][0], corners[1][1] - corners[0][1])
        second = (corners[2][0] - corners[0][0], corners[2][1] - corners[0][1])
        if abs(first[0] * second[1] - first[1] * second[0]) < UV_DEGENERATE_AREA:
            continue
        low = (min(c[0] for c in corners), min(c[1] for c in corners))
        high = (max(c[0] for c in corners), max(c[1] for c in corners))
        tree.insert(triangle, low, high)
    return tree


def uv_find_at(tree, triangles, point, tolerance):
    # UE FQuadTreeQueryHelper::FindFirstTriangle(UV, Tolerance): -Tolerance and 1.0f + Tolerance in float.
    low = -float(tolerance)
    high = float(F(1.0) + tolerance)
    found = [-1, None]

    def check(triangle):
        coord = uv_barycentric(point, *triangles[triangle])
        if min(coord) > low and max(coord) < high:
            found[0], found[1] = triangle, coord
            return False
        return True

    tree.visit(point, point, check)
    return found


def uv_overlaps(a, b, c, low, high, normalized):
    # UE NormalizedAabbTriangleOverlap: the triangle AABB, then the three edge normals as separating
    # axes. Normalized, the box is [0, 1]^2 and its corner projections are 0, x, y and x + y.
    tri_low = (min(a[0], b[0], c[0]), min(a[1], b[1], c[1]))
    tri_high = (max(a[0], b[0], c[0]), max(a[1], b[1], c[1]))
    if tri_low[0] > high[0] or tri_low[1] > high[1] or tri_high[0] < low[0] or tri_high[1] < low[1]:
        return False

    def dot(p, q):
        return p[0] * q[0] + p[1] * q[1]

    for start, end in ((b, c), (c, a), (a, b)):
        axis = (-(end[1] - start[1]), end[0] - start[0])
        if normalized:
            box_low = min(axis[0], axis[1], axis[0] + axis[1], 0.0)
            box_high = max(axis[0], axis[1], axis[0] + axis[1], 0.0)
        else:
            corners = [dot(low, axis), dot((high[0], low[1]), axis), dot((low[0], high[1]), axis), dot(high, axis)]
            box_low = min(corners)
            box_high = max(corners)
        projections = [dot(a, axis), dot(b, axis), dot(c, axis)]
        if box_low > max(projections) or box_high < min(projections):
            return False
    return True


def uv_find_in(tree, triangles, low, high):
    # UE FQuadTreeQueryHelper::FindFirstTriangle(Box): scale = 1 / (max - min), bias = 1 - max * scale.
    size = (high[0] - low[0], high[1] - low[1])
    center = uv_center(low, high)
    found = [-1, None]

    def check(triangle):
        a, b, c = triangles[triangle]
        if size[0] == 0.0 or size[1] == 0.0:
            overlap = uv_overlaps(a, b, c, low, high, False)
        else:
            scale = (1.0 / size[0], 1.0 / size[1])
            bias = (1.0 - high[0] * scale[0], 1.0 - high[1] * scale[1])

            def normalize(p):
                return (scale[0] * p[0] + bias[0], scale[1] * p[1] + bias[1])

            overlap = uv_overlaps(normalize(a), normalize(b), normalize(c), (0.0, 0.0), (1.0, 1.0), True)
        if not overlap:
            return True
        found[0], found[1] = triangle, uv_barycentric(center, a, b, c)
        return False

    tree.visit(low, high, check)
    return found


class UvRandom:
    # Deterministic float32 values in [0, 1) from the PCG step used above.
    def __init__(self, seed):
        self.state = seed & UINT32_MASK

    def next(self):
        self.state = (self.state * PCG_MULTIPLIER + PCG_INCREMENT) & UINT32_MASK
        return F(self.state >> 8) * F(1.0 / 16777216.0)

    def range(self, low, high):
        return F(F(low) + self.next() * F(high - low))


def uv_grid_mesh():
    # Triangle 0 is degenerate and triangle 1 has a NaN corner, so every later triangle number differs
    # from its quadtree node index (the UE off-by-skip result). Then 6 x 6 cells of two triangles.
    nan = F(float("nan"))
    half = F(0.5)
    triangles = [((half, half), (half, half), (F(0.75), F(0.75))), ((F(0.1), F(0.1)), (nan, F(0.2)), (F(0.3), F(0.1)))]
    cells = 6
    for y in range(cells):
        for x in range(cells):
            x0, x1 = F(x / cells), F((x + 1) / cells)
            y0, y1 = F(y / cells), F((y + 1) / cells)
            triangles.append(((x0, y0), (x1, y0), (x1, y1)))
            triangles.append(((x0, y0), (x1, y1), (x0, y1)))
    return triangles


def uv_overlap_mesh():
    # Random triangles of mixed sizes over [-0.25, 1.25]^2: overlapping UVs (first triangle wins),
    # elements outside the root square, large elements kept in parents and duplicated small ones.
    random = UvRandom(0x5EED)
    triangles = []
    for index in range(48):
        size = (0.6, 0.2, 0.05)[index % 3]
        cx, cy = random.range(-0.25, 1.25), random.range(-0.25, 1.25)
        corners = tuple((F(cx + random.range(-size, size)), F(cy + random.range(-size, size))) for _ in range(3))
        triangles.append(corners)
    return triangles


def uv_cluster_mesh():
    # Tiny triangles packed in a 0.002 square: the leaf at depth 8 (1/256 wide) takes all of them.
    random = UvRandom(0xC1A5)
    triangles = []
    for _ in range(40):
        cx, cy = random.range(0.3, 0.302), random.range(0.7, 0.702)
        triangles.append(((cx, cy), (F(cx + F(0.0004)), cy), (cx, F(cy + F(0.0004)))))
    return triangles


UV_MESHES = (("Grid", uv_grid_mesh), ("Overlap", uv_overlap_mesh), ("Cluster", uv_cluster_mesh))
UV_TOLERANCES = (0.0, 1.0e-4, 0.01, 0.1)


def uv_points(mesh_index, triangles):
    points = []
    if mesh_index == 0:
        # Cell centres, edges and vertices of the 6 x 6 grid (k / 12), and points just outside.
        for k in (-1, 0, 1, 2, 5, 6, 7, 11, 12, 13):
            for j in (0, 3, 6, 12):
                points.append((F(k / 12.0), F(j / 12.0)))
        points += [(F(-1.0e-5), F(0.5)), (F(0.25), F(-0.00001)), (F(1.00001), F(0.75)), (F(0.5), F(1.0))]
    elif mesh_index == 2:
        random = UvRandom(0x9013)
        for _ in range(24):
            points.append((random.range(0.2998, 0.3024), random.range(0.6998, 0.7024)))
    random = UvRandom(0x7000 + mesh_index)
    for _ in range(32):
        points.append((random.range(-0.3, 1.3), random.range(-0.3, 1.3)))
    return points


def uv_boxes(mesh_index):
    boxes = []
    if mesh_index == 0:
        third = F(1.0 / 3.0)
        boxes += [((F(0.1), F(0.1)), (F(0.12), F(0.12))), ((third, third), (third, third)),
                  ((F(0.4), F(0.0)), (F(0.4), F(1.0))), ((F(0.0), F(0.55)), (F(1.0), F(0.55))),
                  ((F(-0.5), F(-0.5)), (F(-0.1), F(-0.1))), ((F(-1.0), F(-1.0)), (F(2.0), F(2.0)))]
    elif mesh_index == 2:
        random = UvRandom(0xB0C1)
        for index in range(12):
            size = (0.0006, 0.0001, 0.0)[index % 3]
            x, y = random.range(0.2998, 0.3022), random.range(0.6998, 0.7022)
            boxes.append(((x, y), (F(x + F(random.next() * F(size))), F(y + F(random.next() * F(size))))))
    random = UvRandom(0xB000 + mesh_index)
    for index in range(24):
        size = (0.3, 0.05, 0.004, 0.0)[index % 4]
        x, y = random.range(-0.3, 1.3), random.range(-0.3, 1.3)
        width = F(random.next() * F(size))
        height = F(0.0) if index % 8 == 7 else F(random.next() * F(size))
        boxes.append(((x, y), (F(x + width), F(y + height))))
    return boxes


def double_bits(value):
    return int(np.array([value], dtype=np.float64).view(np.uint64)[0])


def uv_header():
    out = [
        "#pragma once",
        "",
        "#include <Base/Types.h>",
        "",
        "// Generated by Tools/PlumeUeGraphImport/port_goldens.py --uv. Do not edit.",
        "// UE 5.8 UV quadtree(NiagaraUvQuadTree.cpp)와 찾기(NiagaraDataInterfaceStaticMeshUvMapping.cpp)를",
        "// double로 옮기고 Plume 고침을 넣은 모의의 값이다(Docs/Design/Plume/09-DataPorts/",
        "// 09.20.9-Pu8g3UvMapping.ko.md).",
        "// clang-format off",
        "namespace rocks::plume_uv_lookup_goldens {",
        "",
        "// 메시는 삼각형마다 세 꼭짓점 UV(x, y)의 float 비트 6개다. 노드 수·원소 수는 만든 quadtree의 값이다.",
        "struct UvMesh {",
        "    const uint32* uvs;",
        "    int32 triangleCount;",
        "    uint32 nodeCount;",
        "    uint32 elementCount;",
        "};",
        "",
        "// 점 찾기: 메시 번호, 점(float 비트), tolerance(float 비트), 결과 삼각형(없으면 −1), 좌표(double 비트 —",
        "// 없으면 0).",
        "struct PointCase {",
        "    uint32 mesh;",
        "    uint32 point[2];",
        "    uint32 tolerance;",
        "    int32 triangle;",
        "    uint64 bary[3];",
        "};",
        "",
        "// box 찾기: 메시 번호, min·max(float 비트), 결과 삼각형(없으면 −1), box 중심 좌표(double 비트).",
        "struct BoxCase {",
        "    uint32 mesh;",
        "    uint32 min[2];",
        "    uint32 max[2];",
        "    int32 triangle;",
        "    uint64 bary[3];",
        "};",
        "",
    ]

    def bary_text(coord):
        if coord is None:
            return "0, 0, 0"
        return ", ".join("0x%016Xull" % double_bits(value) for value in coord)

    meshes = []
    points = []
    boxes = []
    for mesh_index, (name, make) in enumerate(UV_MESHES):
        corners = make()
        triangles = [tuple((float(u), float(v)) for u, v in triangle) for triangle in corners]
        tree = uv_build(triangles)
        values = [value for triangle in corners for corner in triangle for value in corner]
        out.append("inline constexpr uint32 %sUvs[] = {" % name)
        for start in range(0, len(values), 6):
            out.append("    %s," % hex_bits(values[start:start + 6]))
        out += ["};", ""]
        meshes.append("    {%sUvs, %d, %du, %du}," % (name, len(corners), len(tree.trees), len(tree.nodes)))
        for index, point in enumerate(uv_points(mesh_index, triangles)):
            tolerance = F(UV_TOLERANCES[index % len(UV_TOLERANCES)])
            triangle, coord = uv_find_at(tree, triangles, (float(point[0]), float(point[1])), tolerance)
            points.append("    {%d, {%s}, 0x%08Xu, %d, {%s}}," % (
                mesh_index, hex_bits(point), bits(tolerance), triangle, bary_text(coord)))
        for low, high in uv_boxes(mesh_index):
            triangle, coord = uv_find_in(tree, triangles, (float(low[0]), float(low[1])),
                                         (float(high[0]), float(high[1])))
            boxes.append("    {%d, {%s}, {%s}, %d, {%s}}," % (
                mesh_index, hex_bits(low), hex_bits(high), triangle, bary_text(coord)))
    out += ["inline constexpr UvMesh Meshes[] = {"] + meshes + ["};", ""]
    out += ["inline constexpr PointCase PointCases[] = {"] + points + ["};", ""]
    out += ["inline constexpr BoxCase BoxCases[] = {"] + boxes + ["};", ""]
    out += ["} // namespace rocks::plume_uv_lookup_goldens", "// clang-format on", ""]
    return "\n".join(out)


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--curl-noise", metavar="HEADER", help="write the curl noise golden header to HEADER")
    parser.add_argument("--debug-draw", metavar="HEADER", help="write the debug draw golden header to HEADER")
    parser.add_argument("--alias", metavar="HEADER", help="write the weighted alias table golden header to HEADER")
    parser.add_argument("--uv", metavar="HEADER", help="write the UV triangle lookup golden header to HEADER")
    args = parser.parse_args(argv)
    if not args.curl_noise and not args.debug_draw and not args.alias and not args.uv:
        parser.error("give --curl-noise, --debug-draw, --alias or --uv")
    if args.curl_noise:
        with open(args.curl_noise, "w", encoding="utf-8", newline="\n") as output:
            output.write(curl_noise_header())
    if args.debug_draw:
        with open(args.debug_draw, "w", encoding="utf-8", newline="\n") as output:
            output.write(debug_draw_header())
    if args.alias:
        with open(args.alias, "w", encoding="utf-8", newline="\n") as output:
            output.write(alias_header())
    if args.uv:
        with open(args.uv, "w", encoding="utf-8", newline="\n") as output:
            output.write(uv_header())
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
