"""Writes the subsurface profile atlas row golden header (Docs/Design/Renderer 32.6.9).

Usage: python make_atlas_golden.py [explore]

Without arguments the script writes Engine/Source/Runtime/Renderer/Tests/SubsurfaceProfileAtlasGolden.h
from the independent UE CreateTexture port in ue_subsurface.py. "explore" prints per-profile summaries
(channel differences, near-boundary cells, half subnormal cells) without writing anything. Run
clang-format on the written header afterwards (the repository C++ format).
Profiles: row 0 default skin, scaled_profile (ue_subsurface), wide_profile (DMFP clamp, channel split).
"""
import pathlib
import sys

import numpy as np

import ue_subsurface as g

f32 = np.float32

ROOT = pathlib.Path(__file__).resolve().parents[2]
OUTPUT = ROOT / "Engine/Source/Runtime/Renderer/Tests/SubsurfaceProfileAtlasGolden.h"

# A quantized cell is "near a boundary" when value * 65535.996 lies within value * RELATIVE_MARGIN +
# ABSOLUTE_MARGIN of an integer. The C++ row and this port are bit-identical float operations except
# libm: numpy's float32 exp and power are its own SIMD code (up to 2-3 ulp from the C runtime expf and
# powf), and the kernel normalization carries a few float ulps, about 1e-6 relative at most. A wrong
# call fails the test (a false failure), never hides a difference.
RELATIVE_MARGIN = 1.0e-6
ABSOLUTE_MARGIN = 1.0e-6

# Float16 path spot checks (channel 1): Scaled cells from each row region, and default skin half
# subnormal cells (quantized value 1-3, below the smallest normal half 2^-14 after the 1/65535 scale;
# the Scaled row has none).
HALF_PICKS = [0, 3, 5, 9, 14, 26, 63, 101, 139, 140, 147]
HALF_SUBNORMAL_LIMIT = 4
HALF_SUBNORMAL_PICKS = 2


def wide_profile():
    s = g.default_settings()
    s["enableBurley"] = True
    s["enableMeanFreePath"] = True
    s["surfaceAlbedo"] = g.color(0.2, 0.95, 0.6)
    s["meanFreePathColor"] = g.color(1.0, 0.5, 0.05)
    s["meanFreePathDistance"] = f32(20.0)
    s["worldUnitScale"] = f32(0.05)
    s["tint"] = g.color(1.0, 0.6, 0.2)
    s["boundaryColorBleed"] = g.color(0.5, 0.25, 1.0)
    s["implementation"] = 0
    s["extinctionScale"] = f32(0.5)
    s["normalScale"] = f32(0.05)
    s["distanceScale"] = f32(4.0)
    s["scatteringDistribution"] = f32(-0.4)
    s["ior"] = f32(1.33)
    s["roughness0"] = f32(1.9)
    s["roughness1"] = f32(0.2)
    s["lobeMix"] = f32(0.6)
    s["transmissionTintColor"] = g.color(0.3, 1.0, 0.7)
    return s


PROFILES = [("DefaultSkin", g.default_skin), ("Scaled", g.scaled_profile), ("Wide", wide_profile)]


def flags(settings, channel):
    # Rebuild the row with int() intercepted to see each scaled float value before truncation.
    collected = []

    def fake_int(x):
        collected.append(float(x))
        return int(np.floor(float(x)))

    g.int = fake_int
    try:
        g.build_row(settings, channel, False)
    finally:
        del g.int
    full = float(np.nextafter(f32(65536.0), f32(0.0)))
    out = []
    for v in collected:
        # Exact 0 and exact 1 (clamped) do not move with rounding noise.
        if v == 0.0 or v == full:
            out.append(False)
            continue
        margin = v * RELATIVE_MARGIN + ABSOLUTE_MARGIN
        frac = v - np.floor(v)
        out.append(frac < margin or frac > 1.0 - margin)
    return out


def subnormal_picks():
    row = g.build_row(g.default_skin(), 1, False)
    near = flags(g.default_skin(), 1)
    subnormal = [i for i, q in enumerate(row) if 0 < q < HALF_SUBNORMAL_LIMIT and not near[i]]
    if len(subnormal) < HALF_SUBNORMAL_PICKS:
        sys.exit("the default skin row has too few half subnormal cells away from a boundary")
    return subnormal[:HALF_SUBNORMAL_PICKS]


def explore():
    for name, make in PROFILES:
        rows = [g.build_row(make(), c, False) for c in (0, 1)]
        diff = [i for i in range(len(rows[0])) if rows[0][i] != rows[1][i]]
        print(name, "channel diff cells", diff[:12], len(diff))
        for c in (0, 1):
            f = flags(make(), c)
            near = [i for i, b in enumerate(f) if b]
            small = [i for i, q in enumerate(rows[c]) if 0 < q < HALF_SUBNORMAL_LIMIT]
            print("  channel", c, "near-boundary", near, "half subnormal", small)
        row = rows[1]
        print("  dmfp texel", row[8:12], "albedo", row[4:8], "max", max(row), "zeros", row.count(0))
    print("half subnormal picks", subnormal_picks())


def header():
    lines = []
    lines.append("// 생성 파일이다(Tools/SubsurfaceProfileGolden/make_atlas_golden.py — UE SubsurfaceProfile.cpp")
    lines.append("// CreateTexture·BurleyNormalizedSSS.cpp를 독립으로 옮긴 Python, float32·double 정밀도를 UE와")
    lines.append("// 같게). 고치지 말고 다시 생성한다.")
    lines.append("#pragma once")
    lines.append("")
    lines.append("#include <Base/Types.h>")
    lines.append("")
    lines.append("namespace rocks::render::subsurface_atlas_golden {")
    lines.append("")
    for name, make in PROFILES:
        for c in (0, 1):
            row = g.build_row(make(), c, False)
            near = flags(make(), c)
            lines.append(f"inline constexpr uint16 {name}Channel{c}[] = {{")
            for start in range(0, len(row), 12):
                chunk = ", ".join(str(v) for v in row[start:start + 12])
                lines.append(f"    {chunk},")
            lines.append("};")
            bits = [i for i, b in enumerate(near) if b]
            listed = ", ".join(str(i) for i in bits) if bits else ""
            lines.append("// 경계에 가까운 칸 번호(±1 허용)다.")
            if bits:
                lines.append(f"inline constexpr uint16 {name}Channel{c}NearBoundary[] = {{{listed}}};")
            else:
                lines.append(f"inline constexpr uint16 {name}Channel{c}NearBoundary[] = {{0xffff}};")
            lines.append("")
    half = g.build_row(g.scaled_profile(), 1, True)
    lines.append("// Float16 갈래 확인 칸(Scaled, 채널 1): (칸 번호, half bit).")
    lines.append("inline constexpr uint16 ScaledChannel1Half[][2] = {")
    for p in HALF_PICKS:
        lines.append(f"    {{{p}, {half[p]}}},")
    lines.append("};")
    half = g.build_row(g.default_skin(), 1, True)
    lines.append("// Float16 갈래의 half subnormal 확인 칸(DefaultSkin, 채널 1 — 양자화 값 1–3): (칸 번호,")
    lines.append("// half bit).")
    lines.append("inline constexpr uint16 DefaultSkinChannel1HalfSubnormal[][2] = {")
    for p in subnormal_picks():
        lines.append(f"    {{{p}, {half[p]}}},")
    lines.append("};")
    lines.append("")
    lines.append("} // namespace rocks::render::subsurface_atlas_golden")
    OUTPUT.write_bytes(("\n".join(lines) + "\n").encode("utf-8"))
    print("wrote", OUTPUT)


if __name__ == "__main__":
    if len(sys.argv) > 1 and sys.argv[1] == "explore":
        explore()
    else:
        header()
