"""Live head-up display and instrument screens of the assault lifter, drawn by the pixel shader from the state of the aircraft.

One glyph sheet (T_CockpitGlyphs, signed distances) serves every text. The materials take the state as parameters
(STATE); the scene sets them every frame (SkyCarrierRig.cpp). $text(p, size, "WORDS") and $number(p, size, value, digits)
in the shader code become calls of the glyph functions: p is the offset from the top left of the text, y downwards.
"""
import re

import numpy as np

CELL, SPREAD = 64, 8                                     # pixels per letter, distance that the sheet holds on each side
# name -> default; three values are directions in the world
STATE = {"Forward": (1.0, 0.0, 0.0), "Up": (0.0, 0.0, 1.0), "Velocity": (1.0, 0.0, 0.0), "Ship": (1.0, 0.0, 0.0), "Speed": 640.0, "Altitude": 3000.0,
         "Distance": 1200.0, "Throttle": 0.7, "Load": 1.0, "Gear": 1.0, "Flap": 0.0, "Ramp": 0.0, "Wing": 0.0}


# A little above the clip value of a material (opacityMaskClipValue 0.3333 and one step of 8 bits): what covers this much writes velocity.
STROKE_OPACITY = 0.36


def reach(mask, far):
    """Squared distance of every pixel to the nearest set pixel of its picture, up to far."""
    best = np.where(mask, 0, far * far).astype(np.int32)
    for axis in (1, 2):
        source, limit = best.copy(), mask.shape[axis]
        for k in range(1, far):
            head, tail = ([slice(None)] * 3 for _ in range(2)); head[axis], tail[axis] = slice(0, limit - k), slice(k, limit)
            best[tuple(head)] = np.minimum(best[tuple(head)], source[tuple(tail)] + k * k)
            best[tuple(tail)] = np.minimum(best[tuple(tail)], source[tuple(head)] + k * k)
    return best


def glyph_sheet(font_path, out):
    """16 x 4 letters from the space on, as signed distances: 0.5 on the outline, 1 inside."""
    from PIL import Image, ImageDraw, ImageFont
    scale = 4; big, far = CELL * scale, SPREAD * scale
    font, letters = ImageFont.truetype(str(font_path), int(big * .92)), []
    for i in range(64):
        im = Image.new("L", (big, big), 0)
        ImageDraw.Draw(im).text((big / 2, big * .83), chr(32 + i), fill=255, font=font, anchor="ms"); letters.append(np.asarray(im) > 127)
    letters = np.stack(letters)
    d = (np.sqrt(reach(~letters, far)) - np.sqrt(reach(letters, far))) / scale
    d = d.reshape(4, 16, CELL, scale, CELL, scale).mean((3, 5)).transpose(0, 2, 1, 3).reshape(CELL * 4, CELL * 16)
    Image.fromarray(np.dstack([(np.clip(.5 + d / (2 * SPREAD), 0, 1) * 255 + .5).astype(np.uint8)] * 3)).save(out)


PEN = """
struct Pen
{
    float px;                                            // size of a pixel in the units of the drawing
    float on(float d) { return saturate(0.5 - d / px); }  // inside where d < 0
    float seg(float2 p, float2 a, float2 b, float w)
    {
        float2 d = b - a;
        return on(length(p - a - d * saturate(dot(p - a, d) / max(dot(d, d), 1e-8))) - w);
    }
    float fill(float2 p, float2 c, float2 h) { float2 q = abs(p - c) - h; return on(max(q.x, q.y)); }
    float frame(float2 p, float2 c, float2 h, float w) { float2 q = abs(p - c) - h; return on(abs(max(q.x, q.y)) - w); }
    float ring(float2 p, float r, float w) { return on(abs(length(p) - r) - w); }
    float diamond(float2 p, float r, float w) { return on((abs(abs(p.x) + abs(p.y) - r)) * 0.7071 - w); }
    float glyph(Texture2D sheet, SamplerState state, float2 p, float size, uint code)
    {
        float2 cell = float2(code % 16u, code / 16u);
        float d = (sheet.SampleLevel(state, (cell + float2(p.x + 0.19, p.y)) / float2(16.0, 4.0), 0.0).r - 0.5) * 0.25;
        return saturate(d * size / px + 0.5);
    }
    float word(Texture2D sheet, SamplerState state, float2 p, float size, uint low, uint high, int count)
    {
        p /= size;
        int i = (int)floor(p.x / 0.62);
        if (p.y < 0.0 || p.y >= 1.0 || i < 0 || i >= count)
            return 0.0;
        uint code = i < 5 ? (low >> (6u * (uint)i)) & 63u : (high >> (6u * (uint)(i - 5))) & 63u;
        return glyph(sheet, state, float2(p.x - 0.62 * i, p.y), size, code);
    }
    float number(Texture2D sheet, SamplerState state, float2 p, float size, float value, int digits)
    {
        p /= size;
        int i = (int)floor(p.x / 0.62);
        if (p.y < 0.0 || p.y >= 1.0 || i < 0 || i >= digits)
            return 0.0;
        uint unit = 1u;
        for (int k = i + 1; k < digits; ++k)
            unit *= 10u;
        uint v = (uint)max(value + 0.5, 0.0);
        if (v < unit && unit > 1u)
            return 0.0;
        return glyph(sheet, state, float2(p.x - 0.62 * i, p.y), size, 16u + (v / unit) % 10u);
    }
    // Vertical scale: lines every unit of step, a number every fifth. p: x to the right of the scale's edge, y up, centre 0.
    float tape(Texture2D sheet, SamplerState state, float2 p, float half, float size, float value, float step, float pitch, float side)
    {
        if (abs(p.y) > half)
            return 0.0;
        float at = value / step + p.y / pitch, k = round(at), y = (at - k) * pitch;
        bool major = abs(fmod(abs(k), 5.0)) < 0.5;
        float x = p.x * side, l = seg(float2(x, y), float2(0.0, 0.0), float2(major ? size * 0.7 : size * 0.4, 0.0), size * 0.045);
        l = max(l, seg(float2(x, p.y), float2(0.0, -half), float2(0.0, half), size * 0.04));
        float five = round(at / 5.0) * 5.0, wide = 0.62 * 4.0 * size;
        float2 q = float2(side > 0.0 ? p.x - size : p.x + size + wide, size * 0.5 - (at - five) * pitch);
        return max(l, five >= 0.0 && abs(p.y) > size * 0.9 ? number(sheet, state, q, size, five * step, 4) : 0.0);
    }
    float2 turn(float2 p, float a) { float s = sin(a), c = cos(a); return float2(c * p.x - s * p.y, s * p.x + c * p.y); }
};
Pen pen;
const float Deg = 57.29578;
const float3 Green = float3(0.16, 1.0, 0.46), Cyan = float3(0.16, 0.72, 1.0), Amber = float3(1.0, 0.45, 0.04), White = float3(0.8, 0.95, 1.0), Red = float3(1.0, 0.08, 0.04);
float3 fwd = normalize(Forward), top = normalize(Up), right = normalize(cross(top, fwd));
float pitch = asin(clamp(fwd.z, -1.0, 1.0)) * Deg, roll = atan2(-right.z, top.z), heading = frac(atan2(fwd.y, fwd.x) * Deg / 360.0 + 1.0) * 360.0;
float shipAhead = atan2(dot(Ship, right), dot(Ship, fwd));
float3 light = 0.0;
"""

HUD = PEN + """
// --- the world outside: elevation and azimuth of what this pixel shows, in degrees
float el = asin(clamp(Ray.z, -1.0, 1.0)) * Deg, az = atan2(Ray.y, Ray.x) * Deg;
float spread = max(length(float2(ddx(el), ddy(el))), 0.005);
float path = atan2(Velocity.y, Velocity.x) * Deg;
float a = az - path; a = (a - 360.0 * round(a / 360.0)) * cos(el / Deg);
// the same direction from the seat: right and up, in degrees
float2 seat = float2(atan2(dot(Ray, right), dot(Ray, fwd)), asin(clamp(dot(Ray, top), -1.0, 1.0))) * Deg;
float2 q = float2((UV.x - 0.5) * 1.52, (0.5 - UV.y) * 0.465);      // metres on the glass
float grain = max(length(float2(ddx(q.y), ddy(q.y))), 1e-5);
pen.px = spread;
float l = 0.0;
if (abs(seat.x) < 9.6 && seat.y < 12.8)
{
    float rung = round(el / 5.0) * 5.0, side = abs(a);
    if (abs(rung) > 1.0 && side < 9.0)
    {
        float dash = rung < 0.0 ? step(0.35, frac(side * 1.1)) : 1.0;
        l = pen.on(abs(el - rung) - 0.045) * step(2.6, side) * step(side, 6.0) * dash;
        l = max(l, pen.seg(float2(side, el), float2(6.0, rung), float2(6.0, rung - sign(rung) * 0.7), 0.045));
        l = max(l, $number(float2(a - 6.4, rung + 0.55 - el), 1.1, abs(rung), 2));
        l = max(l, $number(float2(a + 7.8, rung + 0.55 - el), 1.1, abs(rung), 2));
    }
}
// horizon with the compass on it, right across the glass
l = max(l, pen.on(abs(el) - 0.05) * step(2.6, abs(a)));
float five = round(az / 5.0) * 5.0, ten = round(az / 10.0) * 10.0, squeeze = cos(el / Deg);
l = max(l, pen.seg(float2((az - five) * squeeze, el), float2(0.0, 0.0), float2(0.0, abs(five - ten) < 0.5 ? 1.0 : 0.5), 0.045));
l = max(l, 0.8 * $number(float2((az - ten) * squeeze + 0.95, -0.35 - el), 1.0, frac(ten / 360.0 + 1.0) * 360.0 + (abs(ten) < 0.5 ? 360.0 : 0.0), 3));
light += Green * l;

// --- fixed to the aircraft
l = 0.0;
float2 v = float2(atan2(dot(Velocity, right), dot(Velocity, fwd)), asin(clamp(dot(Velocity, top), -1.0, 1.0))) * Deg;
v = clamp(v, float2(-8.0, -4.0), float2(8.0, 13.0));
float2 m = float2(abs(seat.x - v.x), seat.y - v.y);
l = max(pen.ring(m, 0.62, 0.06), max(pen.seg(m, float2(0.62, 0.0), float2(1.9, 0.0), 0.06), pen.seg(m, float2(0.0, 0.62), float2(0.0, 1.4), 0.06)));
m = float2(abs(seat.x), seat.y);
l = max(l, max(pen.seg(m, float2(2.0, 0.0), float2(0.9, 0.0), 0.05), max(pen.seg(m, float2(0.9, 0.0), float2(0.45, -0.7), 0.05), pen.seg(m, float2(0.45, -0.7), float2(0.0, 0.0), 0.05))));
if (abs(seat.y - 5.0) < 10.0)
{
    if (seat.x < -9.0 && seat.x > -16.5)
    {
        float2 p = float2(seat.x + 10.6, seat.y - 5.0);
        l = max(l, pen.tape($sheet, p, 6.5, 0.85, Speed, 10.0, 1.0, -1.0) * step(0.9, abs(p.y)));
        l = max(l, max(pen.frame(p, float2(-1.8, 0.0), float2(1.75, 0.82), 0.05), $number(p * float2(1.0, -1.0) + float2(3.35, 0.62), 1.24, Speed, 4)));
        l = max(l, 0.8 * $text(p * float2(1.0, -1.0) + float2(3.2, 8.0), 0.95, "KM/H"));
        l = max(l, $text(p * float2(1.0, -1.0) + float2(3.6, -6.9), 0.95, "M"));
        l = max(l, $text(p * float2(1.0, -1.0) + float2(2.9, -6.9), 0.95, "0."));
        l = max(l, $number(p * float2(1.0, -1.0) + float2(1.75, -6.9), 0.95, Speed / 11.8, 2));
        l = max(l, $text(p * float2(1.0, -1.0) + float2(3.6, -8.0), 0.95, "G"));
        l = max(l, max($number(p * float2(1.0, -1.0) + float2(2.9, -8.0), 0.95, floor(Load), 1), $text(p * float2(1.0, -1.0) + float2(2.35, -8.0), 0.95, ".")));
        l = max(l, $number(p * float2(1.0, -1.0) + float2(1.85, -8.0), 0.95, floor(frac(Load) * 10.0), 1));
    }
    if (seat.x > 9.0 && seat.x < 16.5)
    {
        float2 p = float2(seat.x - 10.6, seat.y - 5.0);
        l = max(l, pen.tape($sheet, p, 6.5, 0.85, Altitude, 10.0, 1.0, 1.0) * step(0.9, abs(p.y)));
        l = max(l, max(pen.frame(p, float2(1.8, 0.0), float2(1.75, 0.82), 0.05), $number(p * float2(1.0, -1.0) + float2(-0.25, 0.62), 1.24, Altitude, 4)));
        l = max(l, 0.8 * $text(p * float2(1.0, -1.0) + float2(-0.4, 8.0), 0.95, "ALT M"));
        float climb = Velocity.z * Speed / 3.6;
        l = max(l, max($text(p * float2(1.0, -1.0) + float2(-0.2, -6.9), 0.95, "V/S"), $number(p * float2(1.0, -1.0) + float2(-2.7, -6.9), 0.95, abs(climb), 2)));
        l = max(l, pen.seg(float2(p.x, p.y), float2(4.6, 0.0), float2(4.6, clamp(climb * 0.12, -6.0, 6.0)), 0.12));
    }
    if (abs(seat.x) < 9.0)
    {
        // heading box and the bank scale around the middle of the picture
        float2 p = float2(seat.x, seat.y - 14.0);
        l = max(l, max(pen.frame(p, 0.0, float2(1.45, 0.72), 0.05), $number(p * float2(1.0, -1.0) + float2(1.02, 0.55), 1.1, heading, 3)));
        p = float2(seat.x, seat.y - 3.0);
        float r = length(p), bank = atan2(p.x, p.y) * Deg, near10 = clamp(round(bank / 15.0) * 15.0, -60.0, 60.0);
        l = max(l, pen.on(abs((bank - near10) / Deg * r) - 0.045) * step(8.6, r) * step(r, abs(fmod(abs(near10), 30.0)) < 1.0 ? 9.5 : 9.1));
        float2 needle = pen.turn(p, -roll);
        l = max(l, pen.on(max(abs(needle.x) - (8.5 - needle.y) * 0.6, abs(needle.y - 8.1) - 0.4)));
    }
}
light += Green * l;

// the carrier: a diamond on it, or at the edge of the picture on its side
float2 s = float2(shipAhead, asin(clamp(dot(Ship, top), -1.0, 1.0))) * Deg;
bool away = abs(s.x) > 7.5 || s.y < -3.5 || s.y > 12.0;
s = clamp(s, float2(-7.5, -3.5), float2(7.5, 12.0));
m = seat - s;
if (abs(m.x) < 5.0 && abs(m.y) < 5.0)
{
    float blink = away ? 0.55 + 0.45 * step(0.5, frac(Time * 2.0)) : 1.0;
    l = max(pen.diamond(m, 1.0, 0.06), away ? 0.0 : pen.on(length(m) - 0.12));
    l = max(l, max($text(float2(m.x + 0.95, -m.y - 1.2), 0.85, "CV"), $number(float2(m.x + 1.35, -m.y - 2.1), 0.85, Distance, 4)));
    light += Cyan * l * blink;
}

// --- drawn on the glass itself, between the seats: tactical picture
pen.px = grain;
float3 sweep = 0.0;
float2 d = q - float2(0.03, 0.0);
float r = length(d);
if (r < 0.19)
{
    float3 ink = 0.0;
    float north = heading / Deg;
    ink += Cyan * 0.55 * (pen.ring(d, 0.05, 0.0004) + pen.ring(d, 0.10, 0.0004)) + Cyan * pen.ring(d, 0.15, 0.0008);
    float2 compass = pen.turn(d, north);
    float turned = atan2(compass.x, compass.y) * Deg, spoke = round(turned / 10.0) * 10.0;
    bool major = abs(fmod(abs(spoke), 30.0)) < 1.0;
    ink += Cyan * pen.on(abs((turned - spoke) / Deg * r) - 0.0006) * step(0.151, r) * step(r, major ? 0.161 : 0.156);
    float back = frac((atan2(d.x, d.y) / 6.2831853) - Time * 0.22);
    sweep = Cyan * 0.30 * pow(back, 7.0) * step(r, 0.15);
    ink += sweep;
    // own aircraft, field of view, carrier, wingmen
    ink += White * max(pen.seg(float2(abs(d.x), d.y), float2(0.0, 0.010), float2(0.007, -0.008), 0.0009), pen.seg(float2(abs(d.x), d.y), float2(0.007, -0.008), float2(0.0, -0.004), 0.0009));
    ink += Cyan * 0.35 * pen.seg(float2(abs(d.x), d.y), float2(0.006, 0.012), float2(0.070, 0.132), 0.0004);
    float2 cv = 0.15 * saturate(Distance / 4000.0) * float2(sin(shipAhead), cos(shipAhead));
    ink += Amber * max(pen.frame(d, cv, float2(0.0055, 0.0085), 0.0008), $text((d - cv) * float2(1.0, -1.0) + float2(-0.010, 0.007), 0.014, "CV"));
    for (int i = 0; i < 4; ++i)
    {
        float2 at = float2(-0.052 + 0.033 * i, -0.036 - 0.020 * abs(1.5 - i)) + 0.004 * float2(sin(Time * 0.7 + i * 2.1), cos(Time * 0.5 + i * 1.3));
        ink += Green * pen.on(abs(length(d - at) - 0.0036) - 0.0007);
        ink += Green * pen.seg(d, at + float2(0.0, 0.0036), at + float2(0.0, 0.011), 0.0006);
    }
    light += ink;
}
float2 low = float2(q.x, -q.y);                             // from here on y points down
light += Cyan * $text(low - float2(-0.128, -0.212), 0.017, "TAC");
light += Cyan * $text(low - float2(0.125, -0.212), 0.017, "RNG 4KM");
light += Cyan * $text(low - float2(0.125, 0.190), 0.017, "LINK 16");
light += Cyan * max($text(low - float2(-0.145, 0.190), 0.017, "CV"), $number(low - float2(-0.118, 0.190), 0.017, Distance, 5));

// --- right hand side: energy and configuration
if (q.x > 0.24 && q.x < 0.74 && abs(q.y) < 0.21)
{
    float3 ink = 0.0;
    float2 p = low - float2(0.275, -0.135);
    float bars[5] = {Throttle, saturate(Throttle * 0.92 + 0.02 * sin(Time * 7.0)), 0.62 + 0.03 * sin(Time * 0.6), saturate(0.84 - Time * 0.0004), 0.97 + 0.01 * sin(Time * 3.0)};
    int row = (int)floor(p.y / 0.042);
    if (row >= 0 && row < 5 && p.x < 0.225)
    {
        float2 b = float2(p.x, p.y - 0.042 * row - 0.014);
        ink += Green * pen.frame(b, float2(0.120, 0.0), float2(0.052, 0.0085), 0.0006);
        ink += Green * 0.75 * pen.fill(b, float2(0.070 + 0.050 * bars[row], 0.0), float2(0.050 * bars[row], 0.0058)) * step(0.25, frac(b.x * 160.0));
        ink += Green * $number(b - float2(0.178, -0.0085), 0.017, bars[row] * 100.0, 3);
    }
    ink += Green * $text(p - float2(0.0, 0.005), 0.018, "THR 1");
    ink += Green * $text(p - float2(0.0, 0.047), 0.018, "THR 2");
    ink += Green * $text(p - float2(0.0, 0.089), 0.018, "FANS");
    ink += Green * $text(p - float2(0.0, 0.131), 0.018, "FUEL");
    ink += Green * $text(p - float2(0.0, 0.173), 0.018, "HYD");
    p = low - float2(0.525, -0.135);
    float moving = 0.45 + 0.55 * step(0.5, frac(Time * 2.5));
    float states[4] = {Gear, Ramp, Wing, Flap};
    row = (int)floor(p.y / 0.050);
    if (row >= 0 && row < 4 && p.x > 0.0)
    {
        float2 b = float2(p.x, p.y - 0.050 * row);
        float on = states[row];
        bool busy = on > 0.02 && on < 0.98;
        float3 tone = busy ? Amber * moving : (on >= 0.98 ? Green : Green * 0.7);
        ink += tone * pen.frame(b, float2(0.132, 0.016), float2(0.046, 0.0135), 0.0008);
        float t = 0.0;
        if (busy)
            t = $text(b - float2(0.094, 0.0055), 0.020, "TRANSIT");
        else if (row == 0)
            t = on > 0.5 ? $text(b - float2(0.108, 0.0055), 0.020, "DOWN") : $text(b - float2(0.120, 0.0055), 0.020, "UP");
        else if (row == 1)
            t = on > 0.5 ? $text(b - float2(0.108, 0.0055), 0.020, "OPEN") : $text(b - float2(0.108, 0.0055), 0.020, "SHUT");
        else if (row == 2)
            t = on > 0.5 ? $text(b - float2(0.108, 0.0055), 0.020, "FOLD") : $text(b - float2(0.108, 0.0055), 0.020, "LOCK");
        else
            t = on > 0.5 ? $text(b - float2(0.108, 0.0055), 0.020, "LAND") : $text(b - float2(0.108, 0.0055), 0.020, "AUTO");
        ink += tone * t;
    }
    ink += Green * $text(p - float2(0.0, 0.0055), 0.020, "GEAR");
    ink += Green * $text(p - float2(0.0, 0.0555), 0.020, "RAMP");
    ink += Green * $text(p - float2(0.0, 0.1055), 0.020, "WING");
    ink += Green * $text(p - float2(0.0, 0.1555), 0.020, "FLAP");
    light += ink * 0.8;
}
light += Green * 0.8 * $text(low - float2(0.275, -0.180), 0.022, "ENERGY");
light += Green * 0.8 * $text(low - float2(0.525, -0.180), 0.022, "CONFIG");
light += 0.35 * Green * (pen.seg(low, float2(0.275, -0.152), float2(0.475, -0.152), 0.0005) + pen.seg(low, float2(0.525, -0.152), float2(0.705, -0.152), 0.0005));
float edge = saturate((0.755 - abs(q.x)) * 40.0) * saturate((0.2325 - abs(q.y)) * 60.0);
// a: how much of the pixel a stroke covers, however dim its light is. The sweep of the radar is a glow, not a stroke.
float3 stroke = light - sweep;
return float4(light, saturate(3.0 * max(stroke.r, max(stroke.g, stroke.b)))) * edge;
"""

DISPLAY = PEN + """
float2 at = UV * float2(4.0, 2.0);
int cell = (int)floor(at.x) + 4 * (int)floor(at.y);
float2 p = frac(at);
if (cell == 5)
    p.x += 1.0;                                          // the wide screen in the middle spans two cells
pen.px = max(length(float2(ddx(at.y), ddy(at.y))), 1e-4);
light = float3(0.0010, 0.0022, 0.0030);
if (cell == 0)
{
    // flight display: attitude, speed, height, heading
    float2 d = p - float2(0.5, 0.42);
    if (abs(d.x) < 0.27 && abs(d.y) < 0.32)
    {
        float2 e = pen.turn(float2(d.x, -d.y), -roll);
        float up = pitch + e.y * 70.0, rung = round(up / 5.0) * 5.0;
        light = up > 0.0 ? lerp(float3(0.03, 0.20, 0.42), float3(0.01, 0.07, 0.24), saturate(up / 40.0)) : lerp(float3(0.16, 0.070, 0.018), float3(0.06, 0.025, 0.008), saturate(-up / 40.0));
        light += White * pen.on(abs(up) / 70.0 - 0.0025);
        bool ten = abs(fmod(abs(rung), 10.0)) < 1.0;
        if (abs(rung) > 1.0)
        {
            light += White * 0.8 * pen.on(abs(up - rung) / 70.0 - 0.0018) * step(abs(e.x), ten ? 0.10 : 0.05);
            if (ten)
                light += White * 0.8 * $number(float2(e.x - 0.115, (rung - up) / 70.0 + 0.02 - 0.0), 0.042, abs(rung), 2);
        }
        float2 w = float2(abs(d.x), d.y);
        float mark = max(pen.seg(w, float2(0.09, 0.0), float2(0.18, 0.0), 0.007), max(pen.seg(w, float2(0.09, 0.0), float2(0.09, 0.025), 0.006), pen.fill(d, 0.0, 0.007)));
        light = lerp(light, Amber, mark);
        float r = length(d), bank = atan2(d.x, -d.y) * Deg, k = clamp(round(bank / 15.0) * 15.0, -60.0, 60.0);
        light += White * pen.on(abs((bank - k) / Deg * r) - 0.0018) * step(0.268, r) * step(r, 0.292);
        float2 n = pen.turn(float2(d.x, -d.y), -roll);
        light += White * pen.on(max(abs(n.x) - (0.262 - n.y) * 0.6, abs(n.y - 0.250) - 0.012));
    }
    float2 s = float2(p.x - 0.215, 0.42 - p.y), h = float2(p.x - 0.785, 0.42 - p.y);
    light += Green * 0.9 * pen.tape($sheet, s, 0.32, 0.036, Speed, 10.0, 0.040, -1.0) * step(p.x, 0.225) * step(0.032, abs(s.y));
    light += Green * 0.9 * pen.tape($sheet, h, 0.32, 0.036, Altitude, 10.0, 0.040, 1.0) * step(0.775, p.x) * step(0.032, abs(h.y));
    light += White * max(pen.frame(p, float2(0.118, 0.42), float2(0.085, 0.030), 0.002), $number(p - float2(0.045, 0.394), 0.054, Speed, 4));
    light += White * max(pen.frame(p, float2(0.882, 0.42), float2(0.085, 0.030), 0.002), $number(p - float2(0.810, 0.394), 0.054, Altitude, 4));
    // heading strip
    float turned = heading + (p.x - 0.5) * 70.0, k5 = round(turned / 5.0) * 5.0, k10 = round(turned / 10.0) * 10.0;
    if (p.y > 0.80 && p.y < 0.96 && abs(p.x - 0.5) < 0.38)
    {
        light += White * 0.8 * pen.seg(float2((turned - k5) / 70.0, p.y), float2(0.0, 0.82), float2(0.0, abs(k5 - k10) < 0.5 ? 0.85 : 0.837), 0.0018);
        light += White * 0.8 * $number(float2((turned - k10) / 70.0 + 0.036, p.y - 0.862), 0.040, frac(k10 / 360.0 + 1.0) * 360.0 + (frac(k10 / 360.0 + 1.0) < 0.001 ? 360.0 : 0.0), 3);
        light += Amber * pen.on(max(abs(p.x - 0.5) - (0.822 - p.y) * 0.7, abs(p.y - 0.812) - 0.010));
    }
    light += Green * max($text(p - float2(0.20, 0.025), 0.045, "NAV"), max($text(p - float2(0.42, 0.025), 0.045, "ALT"), $text(p - float2(0.64, 0.025), 0.045, "AP ON")));
}
else if (cell == 1)
{
    // engines and lift fans
    float ripple = sin(Time * 5.3) * 0.004 + sin(Time * 11.7) * 0.003;
    float values[4] = {Throttle + ripple, Throttle * 0.985 - ripple, 0.60 + 0.02 * sin(Time * 0.8), 0.61 - 0.02 * sin(Time * 0.7)};
    int2 g = int2(p.x < 0.5 ? 0 : 1, p.y < 0.36 ? 0 : 1);
    if (p.y < 0.72)
    {
        int i = g.x + 2 * g.y;
        float2 d = p - float2(0.27 + 0.46 * g.x, 0.20 + 0.36 * g.y);
        float r = length(d), turned = frac(atan2(-d.x, d.y) / 6.2831853 + 1.0), v = saturate(values[i]);     // 0 at the bottom, clockwise
        float along = saturate((turned - 0.12) / 0.76), inside = step(0.12, turned) * step(turned, 0.88);
        float band = pen.on(abs(r - 0.130) - 0.010) * inside;
        light += lerp(Cyan * 0.10, along < 0.86 ? Green * 0.8 : Red, step(along, v)) * band;
        light += (along > 0.86 ? Red : Cyan * 0.4) * pen.on(abs(r - 0.148) - 0.0025) * inside;
        light += White * $number(d + float2(0.058, 0.040), 0.075, v * 100.0, 3);
        light += Cyan * (i == 0 ? $text(d + float2(0.042, -0.055), 0.042, "N1 L") : i == 1 ? $text(d + float2(0.042, -0.055), 0.042, "N1 R") : i == 2 ? $text(d + float2(0.052, -0.055), 0.042, "FAN L") : $text(d + float2(0.052, -0.055), 0.042, "FAN R"));
    }
    else
    {
        int k = (int)floor((p.x - 0.08) / 0.105);
        float2 b = float2(p.x - 0.08 - 0.105 * k - 0.04, p.y - 0.845);
        if (k >= 0 && k < 8)
        {
            float v = saturate(0.35 + 0.5 * Throttle + 0.10 * sin(k * 2.4) + 0.03 * sin(Time * (2.0 + 0.3 * k) + k));
            light += Cyan * 0.30 * pen.frame(b, 0.0, float2(0.026, 0.085), 0.002);
            float level = 0.08 - 0.16 * v;
            light += (v > 0.86 ? Amber : Green * 0.8) * pen.fill(b, float2(0.0, (level + 0.08) * 0.5), float2(0.020, (0.08 - level) * 0.5));
        }
        light += Cyan * $text(p - float2(0.08, 0.945), 0.036, "EGT");
        light += White * $number(p - float2(0.80, 0.945), 0.036, 540.0 + 320.0 * Throttle + 3.0 * sin(Time * 2.0), 4);
    }
}
else if (cell == 3)
{
    // configuration: plan of the aircraft and what is moving
    float2 d = float2(abs(p.x - 0.5), p.y);
    float plan = 0.0;
    float2 line0[10] = {float2(0.0, 0.10), float2(0.045, 0.17), float2(0.052, 0.30), float2(0.20, 0.42), float2(0.33, 0.56), float2(0.33, 0.60), float2(0.075, 0.56), float2(0.055, 0.70), float2(0.11, 0.79), float2(0.0, 0.79)};
    for (int i = 0; i < 9; ++i)
        plan = max(plan, pen.seg(d, line0[i], line0[i + 1], 0.0028));
    light += Cyan * plan;
    float2 fan = d - float2(0.155, 0.47);
    light += Green * pen.ring(fan, 0.046, 0.0035);
    fan = pen.turn(fan, Time * 9.0);
    light += Green * 0.8 * (pen.seg(fan, float2(-0.036, 0.0), float2(0.036, 0.0), 0.0025) + pen.seg(fan, float2(0.0, -0.036), float2(0.0, 0.036), 0.0025));
    float flash = 0.4 + 0.6 * step(0.5, frac(Time * 2.5));
    float3 gear = Gear > 0.02 && Gear < 0.98 ? Amber * flash : (Gear > 0.5 ? Green : Green * 0.12);
    light += gear * (pen.fill(d, float2(0.0, 0.215), float2(0.012, 0.018)) + pen.fill(d, float2(0.082, 0.60), float2(0.014, 0.024)));
    float3 ramp = Ramp > 0.02 && Ramp < 0.98 ? Amber * flash : (Ramp > 0.5 ? Green : Green * 0.12);
    light += ramp * pen.fill(d, float2(0.0, 0.735), float2(0.040, 0.030));
    light += Cyan * max($text(p - float2(0.05, 0.03), 0.045, "CONFIG"), $text(p - float2(0.73, 0.03), 0.045, "SYS OK"));
    light += Green * max($text(p - float2(0.05, 0.12), 0.036, "HYD 1"), max($text(p - float2(0.05, 0.17), 0.036, "HYD 2"), $text(p - float2(0.05, 0.22), 0.036, "ELEC")));
    light += White * max($text(p - float2(0.73, 0.12), 0.036, "FUEL"), $number(p - float2(0.73, 0.17), 0.045, 6240.0 - Time * 3.0, 4));
    light += gear * (Gear > 0.5 ? $text(p - float2(0.05, 0.90), 0.042, "GEAR DN") : $text(p - float2(0.05, 0.90), 0.042, "GEAR UP"));
    light += ramp * (Ramp > 0.02 ? $text(p - float2(0.42, 0.90), 0.042, "RAMP") : 0.0);
    light += Green * max($text(p - float2(0.70, 0.90), 0.042, "FLAP"), $number(p - float2(0.83, 0.90), 0.042, Flap * 30.0, 2));
}
else if (cell == 4 || cell == 5)
{
    // tactical map, heading up: weather, rings, route to the carrier
    float2 d = float2(p.x - 1.0, 0.60 - p.y);
    float north = heading / Deg;
    float2 g = pen.turn(d, -north) * 5.0 + Time * 0.012 * float2(fwd.y, fwd.x);
    float2 land = g * 1.3; float cloud = 0.0, share = 0.55;
    for (int o = 0; o < 4; ++o)
    {
        float2 i0 = floor(land), f0 = frac(land); f0 = f0 * f0 * (3.0 - 2.0 * f0);
        float n00 = frac(sin(dot(i0, float2(12.9898, 78.233))) * 43758.5453), n10 = frac(sin(dot(i0 + float2(1.0, 0.0), float2(12.9898, 78.233))) * 43758.5453);
        float n01 = frac(sin(dot(i0 + float2(0.0, 1.0), float2(12.9898, 78.233))) * 43758.5453), n11 = frac(sin(dot(i0 + 1.0, float2(12.9898, 78.233))) * 43758.5453);
        cloud += share * lerp(lerp(n00, n10, f0.x), lerp(n01, n11, f0.x), f0.y); share *= 0.5; land *= 2.03;
    }
    light = lerp(float3(0.0015, 0.007, 0.010), float3(0.002, 0.050, 0.030), smoothstep(0.42, 0.60, cloud));
    light = lerp(light, float3(0.075, 0.060, 0.003), smoothstep(0.62, 0.66, cloud));
    light = lerp(light, float3(0.12, 0.012, 0.002), smoothstep(0.73, 0.76, cloud));
    light += Cyan * 0.35 * (pen.ring(d, 0.22, 0.0015) + pen.ring(d, 0.44, 0.0015) + pen.ring(d, 0.66, 0.0015));
    float turned = atan2(d.x, d.y) * Deg, r = length(d), spoke = round((turned + heading) / 10.0) * 10.0;
    light += White * 0.6 * pen.on(abs((turned + heading - spoke) / Deg * r) - 0.0015) * step(0.44, r) * step(r, abs(fmod(abs(spoke), 30.0)) < 1.0 ? 0.475 : 0.458);
    light += Green * 0.22 * pow(frac(turned / 360.0 - Time * 0.16), 9.0) * step(r, 0.66);
    float2 cv = 0.44 * saturate(Distance / 2500.0) * float2(sin(shipAhead), cos(shipAhead));
    light += float3(0.9, 0.12, 0.8) * pen.seg(d, 0.0, cv, 0.0030);
    light += Amber * max(pen.frame(d, cv, float2(0.016, 0.026), 0.003), $text((d - cv) * float2(1.0, -1.0) + float2(-0.030, 0.020), 0.045, "CV"));
    light += White * max(pen.seg(float2(abs(d.x), d.y), float2(0.0, 0.032), float2(0.020, -0.022), 0.0035), pen.seg(float2(abs(d.x), d.y), float2(0.020, -0.022), float2(0.0, -0.012), 0.0035));
    for (int i = 0; i < 5; ++i)
    {
        float t = Time * (0.05 + 0.013 * i) + i * 1.9;
        float2 f1 = float2(0.62 * sin(t) * (i < 3 ? 1.0 : 0.45), 0.12 + 0.26 * cos(t * 0.8 + i));
        light += (i == 4 ? Red : Green) * max(pen.diamond(d - f1, 0.018, 0.0026), pen.seg(d, f1, f1 + 0.05 * float2(cos(t), -sin(t * 0.8 + i)), 0.0020));
    }
    light += Cyan * max($text(p - float2(0.05, 0.03), 0.055, "MAP 2.5"), max($text(p - float2(1.62, 0.03), 0.055, "WX ON"), $text(p - float2(0.05, 0.92), 0.050, "RTE CV")));
    light += White * max($number(p - float2(0.93, 0.03), 0.060, heading, 3), $number(p - float2(1.66, 0.92), 0.050, Distance, 5));
}
// glass over a lit panel: darker towards the rim, and the lines of the picture
float2 rim = cell == 4 || cell == 5 ? float2(min(p.x, 2.0 - p.x), min(p.y, 1.0 - p.y)) : min(p, 1.0 - p);
return light * smoothstep(0.0, 0.02, min(rim.x, rim.y));
"""


def pack(match):
    p, size, text = match.group(1), match.group(2), match.group(3)
    code = [ord(c) - 32 for c in text]
    low, high = (sum(c << (6 * i) for i, c in enumerate(part)) for part in (code[:5], code[5:10]))
    if len(code) > 10 or not all(0 <= c < 64 for c in code):
        raise ValueError(f"cockpit_displays.py: '{text}' does not fit a label")
    return f"pen.word(Glyphs, GlyphsSampler, {p}, {size}, {low}u, {high}u, {len(code)})"


def shader(code):
    code = re.sub(r'\$text\((.+?), ([\d.]+), "([^"]+)"\)', pack, code)
    return code.replace("$number(", "pen.number(Glyphs, GlyphsSampler, ").replace("$sheet", "Glyphs, GlyphsSampler")


def inputs(g, asset_id):
    """The state parameters and the glyph sheet as inputs of the shader code."""
    pins = {name: g.vector_param(name, value) if isinstance(value, tuple) else g.scalar_param(name, value) for name, value in STATE.items()}
    pins["Glyphs"] = g.op("Material.TextureObject", "TextureObjectProperties",
                          {"texture": {"assetId": asset_id("T_CockpitGlyphs"), "expectedClass": "Texture2D"}, "samplerType": "LinearGrayscale"})
    return {"UV": g.uv(), "Time": g.time(), **pins}


def hud(g, asset_id):
    ray = g.mul(g.camera_vector(), -1.0)
    drawn = g.custom("HeadUpDisplay", shader(HUD), "Float4", Ray=ray, **inputs(g, asset_id))
    light = g.mask(drawn, "rgb")
    # AlphaComposite adds the light as it is: Translucent would multiply it by the opacity of the clear glass. Here the pin of
    # the output, not the one of the surface, says how much of the picture behind the glass is covered.
    g.surface("Unlit", EmissiveColor=g.mul(light, g.scalar_param("Strength", 5.0)))
    # The symbols cover the picture behind them and write depth and velocity (the clear glass, at most 0.27, is below the clip
    # value): motion blur then leaves them alone while the sky turns. A thin or dim stroke covers the picture just enough to be
    # above the clip value. Without that it has no velocity of its own and smears along with the sky behind it.
    # They move on the glass, so the history of those pixels is not trusted.
    brightest = g.max_(g.max_(g.mask(light, "r"), g.mask(light, "g")), g.mask(light, "b"))
    glass = g.add_(0.02, g.mul(g.fresnel(4.0, 0.02), 0.25))
    stroke = g.min_(g.mask(drawn, "a"), STROKE_OPACITY)
    g.out(Opacity=g.max_(g.max_(glass, stroke), g.saturate(g.mul(brightest, 0.9))))
    g.op("Material.TemporalResponsivenessOutput", Input=1.0)
    return "head-up display of the assault lifter, drawn from the state of the aircraft", {
        "traits.blendMode": "AlphaComposite", "traits.twoSided": True, "traits.outputTranslucentVelocity": True,
        "traits.translucency.pass": "BeforeDepthOfField"}          # blurs with the cockpit round it, see M_CarrierCanopy


def display(g, asset_id):
    light = g.custom("Instruments", shader(DISPLAY), "Float3", **inputs(g, asset_id))
    g.surface("DefaultLit", BaseColor=(0.01, 0.012, 0.014), Metallic=0.0, Roughness=0.12, Specular=0.5, EmissiveColor=g.mul(light, g.scalar_param("Strength", 3.0)))
    return "instrument screens of the assault lifter, drawn from the state of the aircraft", {}
