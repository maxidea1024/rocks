"""The default atmosphere of the engine (SkyAtmosphereComponent) for the reference pictures: the sunlight that reaches the ground and the
luminance of the sky. The same model as Renderer/SkyAtmosphere.cpp - single scattering with an isotropic term for all further bounces.

python sponza_sky.py    prints the sun and a few directions of the sky"""
import math

import numpy as np

GROUND, TOP = 6360.0, 6420.0                            # km
RAYLEIGH = np.array([.005802, .013558, .0331])          # per km at sea level
MIE, MIE_LOSS, MIE_G = .003996, .000444, .8
OZONE = np.array([.00065, .001881, .000085])
ALBEDO = ((170 / 255 + .055) / 1.055) ** 2.4


def densities(height):
    height = np.maximum(height, 0)
    return np.exp(-height / 8)[..., None], np.exp(-height / 1.2)[..., None], np.clip(1 - np.abs(height - 25) / 15, 0, 1)[..., None]


def loss(height):
    air, dust, ozone = densities(height)
    return RAYLEIGH * air + (MIE + MIE_LOSS) * dust + OZONE * ozone


def to_sphere(r, up, radius):
    """The way from the distance r to the sphere around it: the far hit from inside, the near hit from outside. Infinite if there is none."""
    under = radius * radius - r * r * (1 - up * up)
    root = np.sqrt(np.maximum(under, 0)); way = -r * up + np.where(r > radius, -root, root)
    return np.where((under >= 0) & (way >= 0), way, np.inf)


def passed(r, up, steps=64):
    """What passes from the distance r out of the atmosphere. Nothing passes the ground."""
    r, up = np.broadcast_arrays(np.asarray(r, float), np.asarray(up, float)); way = to_sphere(r, up, TOP); depth = np.zeros(r.shape + (3,))
    for k in range(steps):
        t = way * (k + .5) / steps; depth += loss(np.sqrt(r * r + t * t + 2 * r * t * up) - GROUND) * (way / steps)[..., None]
    blocked = np.isfinite(to_sphere(np.maximum(r, GROUND + 1e-4), up, GROUND)) & (up < 0)
    return np.exp(-depth) * ~blocked[..., None]


def through_air(elevation):
    """The part of the sunlight at the ground. The engine and the baker colour the sun with it (ComputeSkyTransmittanceAtGround: 0.5 km up, 15 samples from the start of each step)."""
    r, up, steps = GROUND + .5, math.sin(elevation), 15; way = float(to_sphere(np.array(r), np.array(up), TOP)); depth = np.zeros(3)
    for k in range(steps):
        t = way * k / steps; depth += loss(np.array(math.sqrt(r * r + t * t + 2 * r * t * up) - GROUND)) * way / steps
    return np.exp(-depth)


def march(r, up, sun_up, view_sun, steps, bounced=None):
    """Light for a sun of one along rays: (light, scattered part of an even light of one). bounced(height, up of the sun) gives the further bounces, and then the phase functions count."""
    floor = np.where(up < 0, to_sphere(np.maximum(r, GROUND + 1e-4), up, GROUND), np.inf); way = np.minimum(floor, to_sphere(r, up, TOP))
    clear, light, even = np.ones(r.shape + (3,)), np.zeros(r.shape + (3,)), np.zeros(r.shape + (3,))
    for k in range(steps):
        a, b = way * (k / steps) ** 2, way * ((k + 1) / steps) ** 2; t = (a + b) / 2
        at = np.sqrt(r * r + t * t + 2 * r * t * up); height = np.maximum(at - GROUND, 0); local = (r * sun_up + t * view_sun) / at
        air, dust, _ = densities(height); out = loss(height); scatter = RAYLEIGH * air + MIE * dust; sun = passed(at, local, 24)
        if bounced is None:
            source = scatter * sun / (4 * math.pi)
        else:
            c = view_sun[..., None]; g = MIE_G
            source = (RAYLEIGH * air * 3 / (16 * math.pi) * (1 + c * c) + MIE * dust * (1 - g * g) / (4 * math.pi * (1 + g * g - 2 * g * c) ** 1.5)) * sun + scatter * bounced(height, local)
        step = np.exp(-out * (b - a)[..., None]); part = clear * (1 - step) / out; light += part * source; even += part * scatter; clear = clear * step
    hit = np.isfinite(floor); local = (r * sun_up + np.where(hit, floor, 0) * view_sun) / GROUND
    if bounced is None:
        light += clear * hit[..., None] * passed(np.full(r.shape, GROUND + 1e-3), local, 24) * np.clip(local, 0, 1)[..., None] * ALBEDO / math.pi
    return light, even


def bounces(size=24):
    """The light of all bounces after the first, by height and by the sun (the multi scattering table of the engine)."""
    heights, ups = np.linspace(.001, TOP - GROUND - .001, size), np.linspace(-.3, 1, size)
    n = np.arange(128); z = 1 - (2 * n + 1) / len(n); turn = n * math.pi * (3 - math.sqrt(5))
    r, up, z, turn = np.broadcast_arrays(GROUND + heights[:, None, None], ups[:, None], z, turn)
    light, even = march(r, z, up, z * up + np.sqrt((1 - z * z) * (1 - up * up)) * np.cos(turn), 20); table = light.mean(2) / (1 - even.mean(2))

    def read(height, up):
        x = np.clip(np.interp(height, heights, np.arange(size)), 0, size - 1.001); y = np.clip((up + .3) / 1.3 * (size - 1), 0, size - 1.001)
        i, j = x.astype(int), y.astype(int); u, v = (x - i)[..., None], (y - j)[..., None]
        return (table[i, j] * (1 - v) + table[i, j + 1] * v) * (1 - u) + (table[i + 1, j] * (1 - v) + table[i + 1, j + 1] * v) * u
    return read


def luminance(directions, to_sun, sunlight):
    """Nits of the sky in unit directions (z up) for the sunlight in lux above the air. Black below the horizon, like the captured sky light."""
    d, s = np.asarray(directions, float), np.asarray(to_sun, float); up = d[..., 2]
    light, _ = march(np.full(up.shape, GROUND + .001), np.maximum(up, 0), np.full(up.shape, s[2]), d @ s, 48, bounces())
    return light * np.asarray(sunlight, float) * (up > 0)[..., None]


def picture(to_sun, sunlight, width=256):
    """The sky as an equirectangular picture of Blender: rows from below to above, the middle column looks along +X, and the turn goes against the clock to the left."""
    x, y = np.meshgrid((np.arange(width) + .5) / width, (np.arange(width // 2) + .5) / (width // 2)); turn, rise = math.pi * (1 - 2 * x), math.pi * (y - .5)
    return luminance(np.stack([np.cos(rise) * np.cos(turn), np.cos(rise) * np.sin(turn), np.sin(rise)], -1), to_sun, sunlight)


if __name__ == "__main__":
    import sponza_layout as plan
    s = plan.SUN; e, a = math.radians(s["elevation"]), math.radians(s["azimuth"]); to_sun = -np.array([math.cos(e) * math.cos(a), math.cos(e) * math.sin(a), -math.sin(e)])
    light = s["lux"] * np.array(s["colour"]); print("sun through the air", np.round(through_air(e), 4), "lux", np.round(light * through_air(e)))
    n = np.arange(2000); z = (n + .5) / len(n); turn = n * math.pi * (3 - math.sqrt(5)); d = np.stack([np.sqrt(1 - z * z) * np.cos(turn), np.sqrt(1 - z * z) * np.sin(turn), z], -1)
    sky = luminance(d, to_sun, light); print("sky on level ground, lux", np.round((sky * z[:, None]).mean(0) * 2 * math.pi)); print("overhead, nits", np.round(luminance(np.array([[0, 0, 1.0]]), to_sun, light)[0]))
