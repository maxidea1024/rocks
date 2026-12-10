"""Prints golden values for the MaterialSchema SubsurfaceProfileMath tests (Docs/Design/Renderer 32.6.5).

Usage: python make_math_golden.py

The values come from the independent UE port in ue_subsurface.py and are printed as C++ float literals
(shortest round-trip form). Engine/Source/Runtime/MaterialSchema/Tests/SubsurfaceProfileMathTests.cpp
and the SubsurfaceProfileSettings defaults copy them by hand.
"""
import numpy as np

import ue_subsurface as g

f32 = np.float32


def lit(v):
    return np.format_float_positional(f32(v), unique=True, trim='-') + "f"


def colour(c):
    return ", ".join(lit(x) for x in c[:3])


def dump(name, s):
    print(name)
    for key in ("surfaceAlbedo", "meanFreePathColor", "tint", "transmissionTintColor"):
        print("  ", key, colour(s[key]))
    for key in ("meanFreePathDistance", "worldUnitScale", "extinctionScale", "distanceScale"):
        print("  ", key, lit(s[key]))


def main():
    print("diffusion", lit(g.diffusion_profile(f32(1.5), f32(0.6), g.search_factor(f32(0.6)), f32(2.0))))
    print("diffusion0", lit(g.diffusion_profile(f32(0.0), f32(0.9), g.search_factor(f32(0.9)), f32(0.5))))
    print("transmission", lit(g.transmission_profile(f32(1.5), f32(0.6), g.search_factor(f32(0.6)), f32(2.0))))
    print("perpendicular", lit(g.perpendicular_factor(f32(0.3))))
    diffuse_surface = f32(1.9) - f32(0.3) + f32(3.5) * np.power(f32(f32(0.3) - f32(0.8)), f32(2.0))
    print("diffuseSurface", lit(diffuse_surface))
    print("searchLight", lit(g.search_factor(f32(0.3))))
    albedo = g.color(0.6, 0.45, 0.3)
    dmfp = g.color(2.0, 1.0, 0.5)
    print("mfpFromDmfp", colour(g.mfp_from_dmfp(albedo, dmfp)))
    print("dmfpFromMfp", colour(g.dmfp_from_mfp(albedo, dmfp)))
    for x in (0.37, 0.5, 1.0):
        a, d = g.map_falloff(f32(x))
        print("falloff", x, lit(a), lit(d))

    # The UE constructor defaults after both upgrades (the SubsurfaceProfileSettings defaults).
    dump("upgradedDefaults", g.upgrade(g.default_settings()))
    # Row 0 default skin (upgraded defaults with the three UE adjustments).
    dump("defaultSkin", g.default_skin())

    # Separable profile whose DMFP stays below 1 (no normalization branch).
    legacy = g.default_settings()
    legacy["falloffColor"] = g.color(0.5, 0.3, 0.2)
    legacy["subsurfaceColor"] = g.color(0.7, 0.6, 0.5)
    legacy["scatterRadius"] = f32(3.0)
    dump("separableSmall", g.upgrade(legacy))

    # Burley DMFP profile whose MFP distance stays above the 0.1 floor.
    legacy = g.default_settings()
    legacy["enableBurley"] = True
    legacy["surfaceAlbedo"] = g.color(0.6, 0.45, 0.3)
    legacy["meanFreePathColor"] = g.color(1.0, 0.5, 0.25)
    legacy["meanFreePathDistance"] = f32(5.0)
    legacy["worldUnitScale"] = f32(0.2)
    legacy["tint"] = g.color(0.9, 0.8, 0.7)
    dump("burleyDmfp", g.upgrade(legacy))


if __name__ == "__main__":
    main()
