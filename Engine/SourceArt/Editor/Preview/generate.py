"""Generates the asset preview backdrop images (Docs/Design/RocksStrata chapter 48, AP1).

Usage: python generate.py [--check]

T_PreviewStudio.hdr  1024 x 512 latitude-longitude studio lighting: a neutral gray gradient and three soft area
                     lights. Neutral gray keeps the colors of the previewed asset.
T_PreviewGrid.png    512 x 512 sRGB floor tile: one tile is 100 cm with 10 cm subdivisions.

Direction of texel (x, y) in the studio image, like the other Rocks latitude-longitude sources (Renderer 28.10.1):
theta = (y + 0.5) / H * pi, phi = ((x + 0.5) / W * 2 - 1) * pi, direction = (sin(theta) sin(phi),
-sin(theta) cos(phi), cos(theta)). World +Z is up.

--check compares the decoded images with the files next to this script and writes nothing.
"""

import argparse
import pathlib
import struct
import sys
import zlib

import numpy

HERE = pathlib.Path(__file__).resolve().parent

STUDIO_WIDTH = 1024
STUDIO_HEIGHT = 512
# Background luminance straight down, at the horizon and straight up.
STUDIO_BOTTOM = 0.10
STUDIO_HORIZON = 0.30
STUDIO_TOP = 0.55
# Area lights: azimuth and elevation of the center in degrees, half width and half height as tangents, corner radius,
# edge softness, luminance. The key light sits where the preview directional light comes from (pitch -40, yaw -67.5).
# The rim light stays at least 50 degrees off the views behind the asset: the mesh cameras look along azimuth 247.5 and
# the material camera along 270, and a light straight behind the asset would wash its color out.
STUDIO_LIGHTS = (
    ('key', 112.5, 40.0, 0.45, 0.35, 0.10, 0.06, 14.0),
    ('fill', 2.5, 15.0, 0.70, 0.50, 0.15, 0.20, 3.0),
    ('rim', 320.0, 30.0, 0.14, 0.60, 0.06, 0.05, 7.0),
)
# The center of an area light is brighter than its edge by this ratio.
STUDIO_LIGHT_FALLOFF = 0.25

GRID_EXTENT = 512
GRID_CELLS = 10
# sRGB bytes and line widths in centimeters.
GRID_BASE = 92
GRID_MINOR = 104
GRID_MAJOR = 128
GRID_MINOR_WIDTH = 0.4
GRID_MAJOR_WIDTH = 1.0
GRID_TILE = 100.0


def smoothstep(low, high, value):
    t = numpy.clip((value - low) / (high - low), 0.0, 1.0)
    return t * t * (3.0 - 2.0 * t)


def studio_directions():
    theta = (numpy.arange(STUDIO_HEIGHT) + 0.5) / STUDIO_HEIGHT * numpy.pi
    phi = ((numpy.arange(STUDIO_WIDTH) + 0.5) / STUDIO_WIDTH * 2.0 - 1.0) * numpy.pi
    sine = numpy.sin(theta)[:, None]
    return numpy.stack((sine * numpy.sin(phi)[None, :], -sine * numpy.cos(phi)[None, :],
                        numpy.broadcast_to(numpy.cos(theta)[:, None], (STUDIO_HEIGHT, STUDIO_WIDTH))), axis=-1)


def studio_light(direction, azimuth, elevation, half_width, half_height, radius, softness, luminance):
    yaw = numpy.radians(azimuth)
    pitch = numpy.radians(elevation)
    center = numpy.array((numpy.cos(pitch) * numpy.cos(yaw), numpy.cos(pitch) * numpy.sin(yaw), numpy.sin(pitch)))
    right = numpy.array((-numpy.sin(yaw), numpy.cos(yaw), 0.0))
    up = numpy.cross(center, right)
    facing = direction @ center
    front = facing > 1e-3
    scale = 1.0 / numpy.where(front, facing, 1.0)
    x = numpy.abs((direction @ right) * scale)
    y = numpy.abs((direction @ up) * scale)
    # Distance to a rounded rectangle on the plane in front of the light (negative inside).
    outside_x = x - (half_width - radius)
    outside_y = y - (half_height - radius)
    distance = numpy.hypot(numpy.maximum(outside_x, 0.0), numpy.maximum(outside_y, 0.0)) \
        + numpy.minimum(numpy.maximum(outside_x, outside_y), 0.0) - radius
    mask = 1.0 - smoothstep(-softness, softness, distance)
    middle = numpy.hypot(x / half_width, y / half_height)
    shade = 1.0 - STUDIO_LIGHT_FALLOFF * smoothstep(0.0, 1.4, middle)
    return numpy.where(front, mask * shade * luminance, 0.0)


def make_studio():
    direction = studio_directions()
    height = direction[..., 2]
    sky = STUDIO_HORIZON + (STUDIO_TOP - STUDIO_HORIZON) * smoothstep(0.0, 1.0, height)
    ground = STUDIO_HORIZON + (STUDIO_BOTTOM - STUDIO_HORIZON) * smoothstep(0.0, 0.6, -height)
    image = numpy.where(height >= 0.0, sky, ground)
    for _, *light in STUDIO_LIGHTS:
        image = image + studio_light(direction, *light)

    return image


def encode_rgbe(image):
    # Gray image: the three mantissas are equal (same encoding as SkyHdriLight.hdr).
    mantissa, exponent = numpy.frexp(image)
    byte = numpy.floor(mantissa * 256.0).astype(numpy.uint8)
    texels = numpy.stack((byte, byte, byte, (exponent + 128).astype(numpy.uint8)), axis=-1)
    header = '#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y {} +X {}\n'.format(*image.shape)
    return header.encode('ascii') + texels.tobytes()


def make_grid():
    # Exact coverage of every line in a texel, so the first mip is already antialiased and the tile wraps.
    texel = GRID_TILE / GRID_EXTENT
    edge = numpy.arange(GRID_EXTENT + 1) * texel

    def coverage(period, width):
        # Integral of the line pattern from 0, lines centered on multiples of the period.
        phase = edge + width * 0.5
        filled = numpy.floor(phase / period) * width + numpy.minimum(numpy.mod(phase, period), width)
        return numpy.diff(filled) / texel

    def lines(period, width):
        along = coverage(period, width)
        return 1.0 - (1.0 - along[None, :]) * (1.0 - along[:, None])

    minor = lines(GRID_TILE / GRID_CELLS, GRID_MINOR_WIDTH)
    major = lines(GRID_TILE, GRID_MAJOR_WIDTH)
    value = GRID_BASE + (GRID_MINOR - GRID_BASE) * minor
    value = value + (GRID_MAJOR - value) * major
    return numpy.floor(value + 0.5).astype(numpy.uint8)


def encode_png(gray):
    height, width = gray.shape
    rgb = numpy.repeat(gray[..., None], 3, axis=-1)
    rows = b''.join(b'\0' + rgb[y].tobytes() for y in range(height))

    def chunk(kind, data):
        return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))

    return b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, 2, 0, 0, 0)) \
        + chunk(b'sRGB', b'\0') + chunk(b'IDAT', zlib.compress(rows, 9)) + chunk(b'IEND', b'')


def png_texels(data):
    # Decodes only what encode_png writes (one IDAT, filter 0), so a different zlib version still compares equal.
    start = data.index(b'IDAT')
    length = struct.unpack('>I', data[start - 4:start])[0]
    return data[8:start - 4], zlib.decompress(data[start + 4:start + 4 + length])


def report(image):
    direction = studio_directions()
    theta = (numpy.arange(STUDIO_HEIGHT) + 0.5) / STUDIO_HEIGHT * numpy.pi
    solid = numpy.sin(theta)[:, None] * (numpy.pi / STUDIO_HEIGHT) * (2.0 * numpy.pi / STUDIO_WIDTH)
    print('mean luminance {:.4f}'.format(float((image * solid).sum() / (4.0 * numpy.pi))))
    for name, normal in (('+Z', (0.0, 0.0, 1.0)), ('-Z', (0.0, 0.0, -1.0))):
        cosine = numpy.maximum(direction @ numpy.array(normal), 0.0)
        print('irradiance {} {:.4f}'.format(name, float((image * solid * cosine).sum())))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--check', action='store_true')
    check = parser.parse_args().check
    studio = make_studio()
    files = {'T_PreviewStudio.hdr': encode_rgbe(studio), 'T_PreviewGrid.png': encode_png(make_grid())}
    failed = False
    for name, data in files.items():
        path = HERE / name
        if not check:
            path.write_bytes(data)
            continue

        stored = path.read_bytes() if path.is_file() else b''
        same = stored == data
        if not same and name.endswith('.png') and stored:
            same = png_texels(stored) == png_texels(data)

        print('{} {}'.format('same' if same else 'DIFFERENT', name))
        failed = failed or not same

    if not check:
        report(studio)

    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
