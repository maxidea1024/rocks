"""UE 5.8 SubsurfaceProfile math and atlas row computation, ported independently for golden values
(Docs/Design/Renderer 32.6.5 and 32.6.9).

Sources: Engine/Source/Runtime/Engine/Private/Rendering/SubsurfaceProfile.cpp (CreateTexture,
upgrades), BurleyNormalizedSSS.cpp (kernels, transmission), Classes/Engine/SubsurfaceScatteringMath.h.
Precision follows UE: float math in float32, FVector (double) where UE uses it, double literals in the
falloff polynomial, and FLinearColor / float as a multiply by the float reciprocal (Color.h).

numpy float32 exp and power are numpy's own SIMD implementations, not the C runtime expf and powf the
engine calls. They may differ by 2-3 ulp at most, so golden consumers compare within a relative 1e-6 or
mark quantized cells near a boundary (make_atlas_golden.py).

Used by make_math_golden.py and make_atlas_golden.py; this module has no entry point.
"""
import sys
import numpy as np

f32 = np.float32
f64 = np.float64

PI = f32(3.1415926535897932)
KERNEL_SIZE = 3
RADIUS_SCALE = 1024
WIDTH = 66
TRANSMISSION_SIZE = 32
KERNEL_OFFSETS = [(6, 13), (19, 9), (28, 6)]
TRANSMISSION_OFFSET = 34


def color(r, g, b, a=1.0):
    return [f32(r), f32(g), f32(b), f32(a)]


def search_factor(a):
    return f32(3.5) + f32(100.0) * np.power(f32(a - f32(0.33)), f32(4.0))


def perpendicular_factor(a):
    return f32(1.85) - a + f32(7.0) * np.power(np.abs(f32(a - f32(0.8))), f32(3.0))


def mfp_from_dmfp(albedo, dmfp):
    # DiffuseMeanFreePath * FLinearColor(FVector(Perp) / FVector(Search)) * 0.6f
    out = []
    for c in range(3):
        ratio = f32(f64(perpendicular_factor(albedo[c])) / f64(search_factor(albedo[c])))
        out.append(f32(dmfp[c] * ratio) * f32(0.6))
    out.append(f32(dmfp[3] * f32(1.0)) * f32(0.6))
    return out


def dmfp_from_mfp(albedo, mfp):
    # MeanFreePath * FLinearColor(FVector(Search) / (FVector(Perp) * 0.6f))
    out = []
    for c in range(3):
        denominator = f64(perpendicular_factor(albedo[c])) * f64(f32(0.6))
        ratio = f32(f64(search_factor(albedo[c])) / denominator)
        out.append(f32(mfp[c] * ratio))
    out.append(f32(mfp[3] * f32(1.0)))
    return out


def diffusion_profile(radius, a, s, l):
    if l <= f32(0.0):
        return f32(0.0)
    inv8pi = f32(1.0) / (f32(8) * PI)
    d = f32(1.0) / s
    r = radius / l
    neg = -r / d
    value = (np.exp(neg) + np.exp(neg / f32(3.0))) / (d * l) * inv8pi
    return a * max(value, f32(0.0))


def transmission_profile(radius, a, s, l):
    if l <= f32(0.0):
        return f32(0.0)
    return f32(0.25) * a * (np.exp(-s * radius / l) + f32(3.0) * np.exp(-s * radius / (f32(3.0) * l)))


def map_falloff(x):
    x = f32(x)
    xd = f64(x)
    x2 = f32(x * x)
    x4 = f32(x2 * x2)
    albedo = f32(f64(0.906) * xd + f64(0.00004))
    dmfp = f32(f64(10.39) * f64(x4) * xd - f64(15.18) * f64(x4) + f64(8.332) * f64(x2) * xd
               - f64(2.039) * f64(x2) + f64(0.7279) * xd - f64(0.0014))
    return albedo, dmfp


def default_settings():
    return {
        "scatterRadius": f32(1.2),
        "subsurfaceColor": color(0.48, 0.41, 0.28),
        "falloffColor": color(1.0, 0.37, 0.3),
        "boundaryColorBleed": color(1.0, 1.0, 1.0),
        "extinctionScale": f32(1.0),
        "scatteringDistribution": f32(0.93),
        "normalScale": f32(0.08),
        "ior": f32(1.55),
        "roughness0": f32(0.75),
        "roughness1": f32(1.30),
        "lobeMix": f32(0.85),
        "enableBurley": False,
        "surfaceAlbedo": color(0.91058, 0.338275, 0.2718),
        "meanFreePathColor": color(1.0, f32(f32(0.1983) / f32(2.229)), f32(f32(0.1607) / f32(2.229))),
        "meanFreePathDistance": f32(f32(1.2) * f32(2.229)),
        "worldUnitScale": f32(0.1),
        "transmissionTintColor": color(1.0, 1.0, 1.0),
        "tint": color(1.0, 1.0, 1.0),
        "implementation": 0,
        "enableMeanFreePath": False,
        "distanceScale": f32(1.0),
    }


def upgrade(s):
    s = dict(s)
    if not s["enableBurley"]:
        albedo = list(s["surfaceAlbedo"])
        mfp = list(s["meanFreePathColor"])
        distance = s["meanFreePathDistance"]
        for c in range(3):
            albedo[c], mfp[c] = map_falloff(s["falloffColor"][c])
        maximum = max(mfp[0], mfp[1], mfp[2])
        if maximum > f32(1):
            inverse = f32(f32(1.0) / maximum)
            mfp = [f32(v * inverse) for v in mfp]
            distance = f32(min(max(f32(s["scatterRadius"] * maximum), f32(0.1)), f32(50.0)))
        s["surfaceAlbedo"] = albedo
        s["meanFreePathColor"] = mfp
        s["meanFreePathDistance"] = f32(distance / f32(f32(2.229) * f32(2.229)))
        s["tint"] = list(s["subsurfaceColor"])
        s["enableBurley"] = True
    if not s["enableMeanFreePath"]:
        old = [f32(v * s["meanFreePathDistance"]) for v in s["meanFreePathColor"]]
        mfp = mfp_from_dmfp(s["surfaceAlbedo"], old)
        distance = max(mfp[0], mfp[1], mfp[2])
        inverse = f32(f32(1.0) / distance)
        colour = [f32(v * inverse) for v in mfp]
        if distance < f32(0.1):
            colour = [f32(v * f32(distance / f32(0.1))) for v in colour]
            distance = f32(0.1)
        s["meanFreePathDistance"] = distance
        s["meanFreePathColor"] = colour
        s["enableMeanFreePath"] = True
        s["worldUnitScale"] = f32(s["worldUnitScale"] / f32(f32(KERNEL_SIZE) / f32(10.0)))
    return s


def default_skin():
    s = upgrade(default_settings())
    s["extinctionScale"] = f32(s["extinctionScale"] * f32(3.1))
    s["distanceScale"] = f32(s["distanceScale"] * f32(10.0))
    s["transmissionTintColor"] = [f32(a * b) for a, b in zip(s["transmissionTintColor"], s["surfaceAlbedo"])]
    return s


def clamped(c, low, high=f32(1.0)):
    return [f32(min(max(v, low), high)) for v in c]


def mirrored_kernel(size, albedo, dmfp, scatter_radius):
    total = size * 2 - 1
    scaling = [search_factor(albedo[c]) for c in range(3)]
    rng = f32(3.0) if total > 20 else f32(2.0)
    exponent = f32(2.0)
    step = f32(f32(2.0) * rng / f32(total - 1))
    kernel = [[f32(0)] * 4 for _ in range(total)]
    for i in range(total):
        o = f32(-rng + f32(i) * step)
        sign = f32(-1.0) if o < f32(0.0) else f32(1.0)
        kernel[i][3] = f32(rng * sign * np.abs(np.power(o, exponent)) / np.power(rng, exponent))
    kernel[total // 2][3] = f32(0.0)
    space = f32(scatter_radius * f32(10.0))
    for i in range(total):
        w0 = np.abs(f32(kernel[i][3] - kernel[i - 1][3])) if i > 0 else f32(0.0)
        w1 = np.abs(f32(kernel[i][3] - kernel[i + 1][3])) if i < total - 1 else f32(0.0)
        area = f32((w0 + w1) / f32(2.0))
        radius = f32(np.abs(kernel[i][3]) * space)
        for c in range(3):
            profile = diffusion_profile(radius, albedo[c], f32(scaling[c]), dmfp[c])
            kernel[i][c] = f32(f64(area) * f64(profile))
    for i in range(total):
        kernel[i][3] = f32(kernel[i][3] * f32(2.0))
    center = kernel[total // 2]
    for i in range(total // 2, 0, -1):
        kernel[i] = kernel[i - 1]
    kernel[0] = center
    sums = [f64(0.0)] * 3
    for i in range(total):
        for c in range(3):
            sums[c] = sums[c] + f64(kernel[i][c])
    for i in range(total):
        kernel[i] = [f32(f64(kernel[i][c]) / sums[c]) for c in range(3)] + [kernel[i][3]]
    out = [kernel[0]]
    for i in range(size - 1):
        out.append(kernel[size + i])
    return out


def transmission(size, extinction, albedo, dmfp, unit, tint):
    unit_scale = f32(unit / f32(0.1))
    inv_unit = f32(f64(1.0) / f64(unit_scale))
    scaling = [search_factor(albedo[c]) for c in range(3)]
    inv_size = f32(f32(1.0) / f32(size))
    out = []
    for i in range(size):
        distance = f32(f32(f32(f32(i) * inv_size) * f32(f32(5.0) * f32(10.0))) * inv_unit)
        offset = f32(f32(f32(0.06) * f32(10.0)) * inv_unit)
        texel = []
        for c in range(3):
            value = transmission_profile(f32(distance + offset), f32(1.0), f32(scaling[c]), dmfp[c])
            texel.append(f32(value * tint[c]))
        texel.append(f32(np.exp(-distance * extinction)))
        out.append(texel)
    out[size - 1] = [f32(0.0)] * 4
    return out


def build_row(settings, channel=1, half=False):
    d = upgrade(settings)
    bias = f32(0.009)
    d["tint"] = clamped(d["tint"], f32(0.0))
    d["meanFreePathColor"] = clamped(d["meanFreePathColor"], bias)
    d["transmissionTintColor"] = clamped(d["transmissionTintColor"], bias)
    d["surfaceAlbedo"] = clamped(d["surfaceAlbedo"], bias)
    row = [[f32(0.0)] * 4 for _ in range(WIDTH)]
    row[0] = list(d["tint"][:3]) + [f32(d["worldUnitScale"] * f32(0.02))]
    mfp = [f32(v * d["meanFreePathDistance"]) for v in d["meanFreePathColor"]]
    dmfp = [f32(v * f32(10.0)) for v in dmfp_from_mfp(d["surfaceAlbedo"], mfp)]
    albedo = list(d["surfaceAlbedo"])
    distance = dmfp if channel == 0 else mfp_from_dmfp(albedo, dmfp)
    maximum = max(distance[0], distance[1], distance[2])
    index = 0 if distance[0] == maximum else (1 if distance[1] == maximum else 2)
    albedo[3] = albedo[index]
    dmfp[3] = dmfp[index]
    dec = f32(f32(1) / f32(f32(0.01) * f32(0.2)))
    dmfp = clamped(dmfp, f32(0.0), dec)
    row[1] = albedo
    row[2] = [f32(v * f32(f32(0.01) * f32(0.2))) for v in dmfp]
    row[4] = list(d["boundaryColorBleed"][:3]) + [f32(0.0 if d["implementation"] == 0 else 1.0)]
    average = f32(f32(d["roughness0"] * f32(f32(1.0) - d["lobeMix"])) + f32(d["roughness1"] * d["lobeMix"]))
    row[5] = [f32(min(max(f32(d["roughness0"] / f32(2.0)), f32(0)), f32(1))),
              f32(min(max(f32(d["roughness1"] / f32(2.0)), f32(0)), f32(1))),
              d["lobeMix"],
              f32(min(max(f32(average / f32(2.0)), f32(0)), f32(1)))]
    row[3] = [f32(d["extinctionScale"] * f32(0.01)), d["normalScale"],
              f32(f32(d["scatteringDistribution"] + f32(1.0)) * f32(0.5)), f32(f32(1.0) / d["ior"])]
    scatter = f32(max(f32(max(dmfp) * f32(0.1)), f32(0.1)))
    for offset, size in KERNEL_OFFSETS:
        kernel = mirrored_kernel(size, albedo, dmfp, scatter)
        for i in range(size):
            row[offset + i] = list(kernel[i])
    scatter = f32(scatter * f32(d["worldUnitScale"] * f32(10.0)))
    trans = transmission(TRANSMISSION_SIZE, d["extinctionScale"], albedo, dmfp,
                         f32(d["worldUnitScale"] * d["distanceScale"]), d["transmissionTintColor"])
    for i in range(TRANSMISSION_SIZE):
        row[TRANSMISSION_OFFSET + i] = trans[i]
    float_scale = np.nextafter(f32(65536.0), f32(0.0))
    platform_scale = f32(f32(1.0) / f32(f32(65536.0) - f32(1.0)))
    out = []
    for pos in range(WIDTH):
        texel = list(row[pos])
        if 6 <= pos < 6 + 28:
            texel[3] = f32(texel[3] * f32(f32(1.0) / f32(3.0)))
            texel[3] = f32(texel[3] * f32(scatter / f32(RADIUS_SCALE)))
        for c in range(4):
            value = min(max(texel[c], f32(0.0)), f32(1.0))
            q = int(f32(value * float_scale))
            if half:
                out.append(int(np.float16(f32(f32(q) * platform_scale)).view(np.uint16)))
            else:
                out.append(q)
    return out


def scaled_profile():
    s = default_settings()
    s["enableBurley"] = True
    s["enableMeanFreePath"] = True
    s["surfaceAlbedo"] = color(0.6, 0.45, 0.3)
    s["meanFreePathColor"] = color(0.4, 1.0, 0.7)
    s["meanFreePathDistance"] = f32(3.5)
    s["worldUnitScale"] = f32(0.5)
    s["tint"] = color(0.9, 0.8, 0.7)
    s["boundaryColorBleed"] = color(0.8, 0.9, 1.0)
    s["implementation"] = 1
    s["extinctionScale"] = f32(2.0)
    s["normalScale"] = f32(0.2)
    s["distanceScale"] = f32(2.0)
    s["scatteringDistribution"] = f32(0.5)
    s["ior"] = f32(1.4)
    s["roughness0"] = f32(0.6)
    s["roughness1"] = f32(1.6)
    s["lobeMix"] = f32(0.3)
    s["transmissionTintColor"] = color(0.9, 0.5, 0.4)
    return s

