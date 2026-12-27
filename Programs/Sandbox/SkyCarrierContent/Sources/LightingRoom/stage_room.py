"""Models of the lighting room: walls, floor and ceiling are separate modules, so every surface gets its own distance field and
light cards. Wall modules stand at the origin, the room side looks along -Y."""
import math
import random

from mathutils import Matrix, Vector

from room_lib import Part

TALL, WIDE = 4.2, 2.0                                   # clear height, width of a wall module
RY90, RX90 = Matrix.Rotation(math.pi / 2, 3, "Y"), Matrix.Rotation(math.pi / 2, 3, "X")


def tile(name, mat, depth, seam=.004, soft=.004):
    p = Part(name); p.slab((0, 0, -depth / 2), (WIDE - seam, WIDE - seam, depth), mat, soft); return p


def ceiling(name):
    """Ceiling tile: a coffered plate with a seam, screws and a slot diffuser."""
    p = Part(name); p.slab((0, 0, .10), (WIDE, WIDE, .12), "FrameGrey", 0)
    for x in (-.5, .5):
        p.slab((x, 0, .035), (.985, 1.985, .05), "PanelWhite", .010)
        for y in (-.92, .92):
            for dx in (-.42, .42):
                p.screw((x + dx, y, .010), (0, 0, -1), .010)
    p.slab((0, 0, .012), (.10, 1.2, .012), "TrimBlack", .004)
    for y in (k * .05 for k in range(-11, 12)):
        p.slab((0, y, .004), (.085, .008, .02), "FrameGrey", .002)
    return p


def shell(p, plain=False):
    """Back plate, plinth and head of every wall module."""
    p.slab((0, .16, TALL / 2), (WIDE, .12, TALL + .2), "FrameGrey", 0)
    p.slab((0, -.02, .11), (WIDE - .004, .24, .22), "PanelWhite", .022)
    p.slab((0, .03, .245), (WIDE - .004, .14, .03), "TrimBlack", .006)
    p.slab((0, .02, TALL - .17), (WIDE - .004, .16, .34), "PanelWhite", .022)
    p.slab((0, .05, TALL - .365), (WIDE - .004, .10, .03), "TrimBlack", .006)
    if plain:
        p.slab((0, .055, (TALL - .60) / 2 + .245), (WIDE - .006, .09, TALL - .66), "PanelWhite", .010)


def handle(p, x, z, y=-.02, tall=.16, mat="CableOrange"):
    p.slab((x, y - .004, z), (.055, .016, tall + .05), "FrameGrey", .005)
    p.rail([(x, y - .008, z - tall / 2), (x, y - .055, z - tall / 2), (x, y - .055, z + tall / 2), (x, y - .008, z + tall / 2)], .010, mat, .03)


def lockers(name):
    """Four deep drawers in a white frame."""
    p = Part(name); shell(p)
    for x in (-.955, .955):
        p.slab((x, .02, 2.05), (.085, .16, 3.55), "PanelWhite", .016)
    rows, lo, hi = 4, .29, 3.79; step = (hi - lo) / rows
    for k in range(rows):
        z = lo + step * (k + .5)
        p.slab((0, .075, z), (1.83, .05, step - .11), "PanelGrey", .012)
        p.slab((0, .052, z), (1.70, .03, step - .24), "PanelGrey", .014)
        p.slab((0, .02, z + step / 2), (1.83, .15, .085), "PanelWhite", .016)
        for x in (-.80, .80):
            for dz in (-.27, .27):
                p.screw((x, .036, z + dz), (0, -1, 0), .011)
        handle(p, .70, z, .035, .20)
        p.label((-.60, .0355, z + .19), (.20, .10), ("Barcode", "Number", "Text", "Lines")[k])
        for j in range(7):
            p.slab((-.10 + j * .035, .034, z - .20), (.012, .012, .10), "TrimBlack", .003)
    return p


def cabinets(name):
    """Two tall doors, a bay of small doors above, and stencilled side strips."""
    p = Part(name); shell(p); p.slab((0, .09, 2.0), (1.99, .04, 3.5), "FrameGrey", .004)
    for s in (-1, 1):
        x = s * .375
        p.slab((x, .045, 1.40), (.735, .06, 2.20), "PanelWhite", .012)
        for z, tall in ((.72, .60), (1.40, .56), (2.08, .60)):
            p.slab((x, .012, z), (.56, .018, tall), "PanelWhite", .008); p.slab((x, .003, z), (.50, .010, tall - .06), "FrameGrey", .004)
        handle(p, s * .065, 1.42, .012, .34, "Chrome")
        for z in (.45, 1.40, 2.35):
            p.drum((s * .752, .008, z - .06), (s * .752, .008, z + .06), .014, "Steel", .004, 16)
        p.slab((x, .045, 3.16), (.735, .06, 1.22), "PanelWhite", .012)
        for k in range(9):
            p.slab((x, .012, 2.78 + k * .055), (.50, .04, .022), "FrameGrey", .005, Matrix.Rotation(.5, 3, "X"))
        p.label((x, .0135, 3.52), (.30, .15), "Arrow" if s < 0 else "Text")
        p.slab((s * .875, .035, 2.02), (.235, .09, 3.45), "PanelWhite", .014)
        for z, kind in ((3.35, "Cross"), (2.75, "Hazard"), (1.55, "Hazard"), (.95, "Lines")):
            p.label((s * .875, -.0115, z), (.13, .26 if kind == "Hazard" else .13), kind)
        for z in (.40, 1.25, 2.15, 3.05, 3.62):
            for dx in (-.09, .09):
                p.screw((s * .875 + dx, -.010, z), (0, -1, 0), .008)
    return p


def console(name, left, right):
    """Work place: desk, two large displays, key fields, instruments and pipes."""
    p, rng = Part(name), random.Random(len(name) + ord(left[0])); shell(p, True)
    p.slab((0, .0, 2.02), (1.90, .06, 1.62), "FrameGrey", .014)
    for x, kind in ((-.48, left), (.48, right)):
        p.slab((x, -.055, 2.42), (.84, .07, .56), "TrimBlack", .014); p.slab((x, -.036, 2.42), (.90, .05, .62), "PanelWhite", .012)
        p.screen((x, -.0915, 2.42), (.76, .475), kind)
    for x, kind in ((-.70, "Grid"), (-.22, "Vitals"), (.62, "Scan")):
        p.slab((x, -.050, 1.76), (.42, .07, .34), "PanelWhite", .012); p.slab((x, -.064, 1.78), (.37, .06, .26), "TrimBlack", .010); p.screen((x, -.0950, 1.78), (.33, .215), kind)
    p.slab((.20, -.035, 1.76), (.30, .05, .40), "PanelWhite", .012)
    for i in range(4):
        for j in range(6):
            lit = rng.random() < .55
            p.slab((.10 + i * .066, -.064, 1.62 + j * .056), (.045, .016, .036), "KeyLight" if lit else "FrameGrey", .005)
    p.slab((0, -.27, 1.16), (1.86, .56, .07), "PanelWhite", .026)                                      # desk
    p.slab((0, -.53, 1.16), (1.80, .035, .045), "TrimBlack", .010)
    for x in (-.55, .42):
        p.slab((x, -.30, 1.212), (.52, .20, .034), "PanelGrey", .010, Matrix.Rotation(.10, 3, "X"))
        for i in range(12):
            for j in range(4):
                p.slab((x - .215 + i * .039, -.368 + j * .044, 1.227 + j * .0045), (.031, .034, .012), "KeyLight" if rng.random() < .12 else "PanelWhite", .004, Matrix.Rotation(.10, 3, "X"))
    for x in (-.82, .82):
        p.slab((x, -.12, .74), (.10, .30, .78), "PanelWhite", .020)
        p.slab((x, -.30, .98), (.07, .40, .10), "PanelWhite", .018, Matrix.Rotation(.45, 3, "X"))
    p.slab((0, -.02, .72), (1.44, .10, .70), "PanelGrey", .014)
    for k in range(5):
        p.drum((-.60 + k * .10, -.09, .38), (-.60 + k * .10, -.09, 1.05), .022 if k % 2 else .032, "Steel" if k % 2 else "PanelWhite", .006, 18)
    for x in (-.93, .93):
        for z in (1.35, 2.70):
            p.screw((x, -.032, z), (0, -1, 0), .011)
    p.slab((0, -.02, 3.10), (1.86, .10, .30), "PanelWhite", .020); p.slab((0, -.078, 3.10), (1.70, .03, .075), "LightStrip", .006)
    p.label((-.80, -.0705, 3.20), (.14, .07), "Number")
    return p


def bright(name):
    """Plain wall with a light trough at head height, pipes and a service hatch."""
    p = Part(name); shell(p, True)
    p.slab((0, -.03, 3.12), (1.99, .13, .30), "PanelWhite", .028); p.slab((0, -.098, 3.12), (1.96, .03, .11), "LightStrip", .008)
    p.slab((-.42, .0, 1.62), (.86, .03, 1.30), "PanelWhite", .012); p.slab((-.42, -.014, 1.62), (.74, .02, 1.16), "FrameGrey", .008)
    for x in (-.76, -.08):
        for z in (1.10, 1.62, 2.14):
            p.screw((x, -.0255, z), (0, -1, 0), .010)
    p.label((-.42, -.0255, 1.95), (.36, .18), "Stop"); handle(p, -.16, 1.55, -.024, .18)
    for k, (r, mat) in enumerate(((.030, "Steel"), (.022, "PanelWhite"), (.030, "Steel"), (.016, "CableOrange"))):
        x = .36 + k * .13; p.rail([(x, .02, .30), (x, -.065, .30), (x, -.065, 2.86), (x, .02, 2.86)], r, mat, .06)
        for z in (.70, 1.60, 2.50):
            p.slab((x, -.030, z), (r * 3.2, .085, .05), "FrameGrey", .008)
    p.slab((.55, -.02, 1.16), (.62, .06, .20), "PanelGrey", .012)
    return p


def door(name):
    """Sliding door of two leaves with narrow windows and a lit frame."""
    p = Part(name); shell(p); p.slab((0, .10, 1.9), (1.99, .03, 3.6), "FrameGrey", 0)
    for s in (-1, 1):
        p.slab((s * .90, .0, 1.62), (.19, .20, 2.80), "PanelWhite", .030); p.slab((s * .792, -.03, 1.62), (.022, .10, 2.55), "LightStrip", .005)
        p.slab((s * .392, .065, 1.60), (.772, .06, 2.72), "PanelWhite", .012)
        p.slab((s * .392, .028, .70), (.62, .022, .72), "FrameGrey", .010); p.slab((s * .392, .028, 1.62), (.62, .022, .86), "FrameGrey", .010)
        p.slab((s * .30, .015, 2.42), (.16, .05, .52), "TrimBlack", .016); p.slab((s * .392, .014, 1.18), (.62, .010, .05), "CableOrange", .003)
        p.label((s * .392, .0165, 1.72), (.30, .15), "Number" if s < 0 else "Arrow")
        for z in (.40, 1.00, 1.24, 2.00):
            for dx in (-.27, .27):
                p.screw((s * .392 + dx, .017, z), (0, -1, 0), .009)
    p.slab((0, .0, 3.12), (1.98, .20, .24), "PanelWhite", .030); p.slab((0, -.102, 3.12), (.60, .02, .07), "LightBlue", .006)
    p.slab((0, .05, 3.55), (1.98, .10, .56), "PanelWhite", .012)
    p.slab((.90, -.115, 1.30), (.10, .035, .18), "TrimBlack", .010); p.slab((.90, -.135, 1.33), (.06, .01, .05), "KeyLight", .003)
    return p


def column(name):
    """Service column: chamfered shaft with light strips, gas canisters and looped cables."""
    p = Part(name); h = .42
    p.slab((0, 0, .16), (1.06, 1.06, .32), "PanelWhite", .05); p.slab((0, 0, TALL - .16), (1.02, 1.02, .32), "PanelWhite", .05)
    p.slab((0, 0, TALL / 2), (.60, .60, TALL), "PanelWhite", .02)
    for k in range(4):
        m = Matrix.Rotation(k * math.pi / 2, 3, "Z"); at = lambda x, y, z: m @ Vector((x, y, z))
        p.slab(at(0, -h + .06, TALL / 2), (.40, .14, 3.60), "PanelWhite", .022, m)
        for s in (-1, 1):
            p.slab(at(s * .262, -h + .115, TALL / 2), (.085, .05, 3.52), "LightStrip", .010, m)
        p.slab(at(.370, -h + .050, TALL / 2), (.10, .10, 3.60), "PanelWhite", .024, m)                # the corner that this side shares with the next one
        for z in (.75, 1.35, 1.95, 2.55, 3.15):
            p.slab(at(0, -h - .012, z), (.385, .010, .012), "TrimBlack", .002, m)
        p.slab(at(0, -h - .030, 1.86), (.24, .07, .46), "FrameGrey", .022, m)                        # canister holder
        p.drum(at(0, -h - .115, 1.52), at(0, -h - .115, 2.12), .068, "ShellWhite", .03, 32)
        p.drum(at(0, -h - .115, 2.10), at(0, -h - .115, 2.18), .040, "Steel", .01, 24); p.drum(at(0, -h - .115, 1.44), at(0, -h - .115, 1.53), .044, "Steel", .01, 24)
        for z in (1.68, 1.96):
            p.drum(at(0, -h - .115, z - .022), at(0, -h - .115, z + .022), .074, "TrimBlack", .006, 32)
        for s in (-1, 1):
            p.rail([at(s * .10, -h, 1.26), at(s * .10, -h - .10, 1.24), at(s * (.13 if s > 0 else .06), -h - .13, 1.0), at(s * .10, -h - .09, .78), at(s * .10, -h, .76)], .016, "CableOrange", .10)
            for z in (1.26, .76):
                p.drum(at(s * .10, -h - .02, z), at(s * .10, -h - .045, z), .030, "Steel", .006, 20)
        p.label(at(0, -h - .0115, 2.80), (.18, .18), "Stop" if k % 2 else "Cross", m); p.label(at(0, -h - .0115, .50), (.24, .12), "Text", m)
        p.slab(at(0, -.55, .17), (.60, .02, .10), "FrameGrey", .006, m)
    return p


def platform(name):
    """Raised racetrack with a ring of light in its edge."""
    p = Part(name); half = 1.45
    p.track(1.20, half, 0, .10, "PanelGrey", .02)
    p.revolve([(1.18, .09), (1.18, .135), (1.165, .150), (1.10, .158), (1.085, .150), (1.085, .09)], "FrameGrey", half)
    p.revolve([(1.085, .10), (1.085, .149), (.925, .149), (.925, .10)], ["LightWhite"] * 3 + ["FrameGrey"], half)
    p.revolve([(.925, .09), (.925, .150), (.910, .158), (.865, .158), (.850, .150), (.850, .09)], "Steel", half)
    p.track(.852, half, .08, .152, "FloorGloss", .004)
    for x, y, long, turn in ((-.9, 1.005, .62, 0), (.55, 1.005, .80, 0), (.9, -1.005, .62, 0), (-.55, -1.005, .80, 0)):    # shutters over the ring
        p.slab((x, y, .154), (long, .172, .014), "FrameGrey", .005)
    for s in (-1, 1):
        for k in range(4):
            a = (k - 1.5) * .62; at = Vector((s * (half + 1.14 * math.cos(a)), 1.14 * math.sin(a), .157)); p.screw(at, (0, 0, 1), .014)
        for r in (.62, .56):
            path = [Vector((s * (half + r * math.cos(a)), r * math.sin(a), .1535)) for a in (-.6 + 1.2 * i / 20 for i in range(21))]; p.tube(path, .006, "TrimBlack", 8)
    for x in (k * .5 for k in range(-3, 4)):
        for s in (-1, 1):
            p.screw((x, s * 1.14, .157), (0, 0, 1), .014)
    return p


def lamp(name):
    """The big ceiling light: nested racetracks that hang below the ceiling. The origin lies in the ceiling plane."""
    p = Part(name); half = 1.55
    p.revolve([(2.02, .02), (2.02, -.30), (1.97, -.40), (1.86, -.46), (1.80, -.46), (1.80, .02)], "PanelWhite", half)
    p.revolve([(1.80, -.30), (1.80, -.475), (1.75, -.485), (1.72, -.475), (1.72, -.30)], "TrimBlack", half)
    p.revolve([(1.72, -.30), (1.72, -.500), (1.69, -.515), (1.60, -.515), (1.585, -.500), (1.585, -.30)], "ShellWhite", half)
    p.revolve([(1.585, -.30), (1.585, -.500), (1.505, -.500), (1.505, -.30)], ["FrameGrey", "LightWhite", "FrameGrey", "FrameGrey"], half)
    p.revolve([(1.505, -.30), (1.505, -.530), (1.485, -.545), (1.425, -.545), (1.405, -.530), (1.405, -.30)], "ShellWhite", half)
    p.revolve([(1.405, -.30), (1.405, -.520), (1.330, -.520), (1.330, -.30)], ["FrameGrey", "LightWhite", "FrameGrey", "FrameGrey"], half)
    p.revolve([(1.330, -.30), (1.330, -.545), (1.300, -.562), (1.215, -.562), (1.190, -.540), (1.190, -.30)], "ShellWhite", half)
    p.revolve([(1.190, -.30), (1.190, -.515), (.830, -.515), (.830, -.30)], ["FrameGrey", "LightWhite", "FrameGrey", "FrameGrey"], half)
    p.revolve([(.830, -.30), (.830, -.548), (.805, -.565), (.700, -.565), (.685, -.550), (.685, -.30)], "ShellWhite", half)
    p.revolve([(.685, -.30), (.685, -.555), (.670, -.572), (.630, -.572), (.615, -.555), (.615, -.30)], "TrimBlack", half)
    p.track(.617, half, -.545, -.30, "ShellWhite", .010)
    p.revolve([(1.98, -.29), (1.98, -.30), (.60, -.30), (.60, -.29)], "FrameGrey", half)                  # closes the housing
    for s in (-1, 1):                                                                                 # shutters over the bands
        for x, y, long, wide, z in ((-.8, 1.545, .9, .085, -.507), (.7, 1.367, .7, .08, -.527), (-1.1, 1.367, .5, .08, -.527), (1.2, 1.545, .4, .085, -.507)):
            p.slab((s * x, s * y, z), (long, wide, .016), "PanelGrey", .004)
        for k in range(9):
            a = (k - 4) * .34; p.screw((s * (half + 1.255 * math.cos(a)), 1.255 * math.sin(a), -.561), (0, 0, -1), .012)
            p.slab((s * (half + 2.015 * math.cos(a)), 2.015 * math.sin(a), -.16), (.03, .22, .07), "PanelGrey", .008, Matrix.Rotation(a if s > 0 else math.pi - a, 3, "Z"))
    for x in (k * .5 for k in range(-3, 4)):
        for s in (-1, 1):
            p.screw((x, s * 1.255, -.561), (0, 0, -1), .012); p.slab((x, s * 2.015, -.16), (.22, .03, .07), "PanelGrey", .008)
    return p


def scan_ring(name):
    """Scanner: a moulded ring on a foot, lit inside. The ring stands across X, its middle 1.42 m above the floor."""
    p = Part(name); at, big = (0, 0, 1.42), 1.02; m = RY90
    prof = [(big + .115 * math.cos(a), .20 * math.sin(a) * (1 if abs(math.sin(a)) < .9 else .985)) for a in (math.tau * (i + .5) / 28 for i in range(28))]
    prof = [(max(r, big - .085), z) for r, z in prof]
    p.revolve(prof, "ShellWhite", at=at, rot=m, sides=72)
    p.revolve([(big - .078, -.115), (big - .078, .115), (big - .096, .115), (big - .096, -.115)], ["FrameGrey", "FrameGrey", "LightBlue", "FrameGrey"], at=at, rot=m, sides=72)
    for z in (-.128, .128):
        p.revolve([(big - .075, z - .010), (big - .075, z + .010), (big - .102, z + .010), (big - .102, z - .010)], "Steel", at=at, rot=m, sides=72)
    p.revolve([(big + .112, -.030), (big + .112, .030), (big + .121, .022), (big + .121, -.022)], "TrimBlack", at=at, rot=m, sides=72)
    for k in range(12):
        a = math.tau * (k + .5) / 12; out = Vector((0, math.sin(a), math.cos(a)))
        for s in (-1, 1):
            p.screw(Vector(at) + out * (big + .045) + Vector((s * .188, 0, 0)), Vector((s, 0, 0)) + out * .35, .016)
        if k in (0, 1, 10, 11):
            p.drum(Vector(at) + out * (big + .10), Vector(at) + out * (big + .20), .040, "ShellWhite", .012, 28); p.drum(Vector(at) + out * (big + .19), Vector(at) + out * (big + .215), .026, "Steel", .006, 20)
    for y in (-.46, .46):
        p.slab((0, y, .36), (.34, .30, .42), "ShellWhite", .05, taper=(.8, .8)); p.slab((0, y, .185), (.52, .46, .06), "FrameGrey", .02)
        for x in (-.21, .21):
            p.screw((x, y, .215), (0, 0, 1), .018)
    p.slab((0, 0, .27), (.30, .90, .22), "ShellWhite", .05)
    p.slab((-.215, .62, .84), (.05, .20, .13), "TrimBlack", .012, Matrix.Rotation(-.7, 3, "X")); p.slab((-.243, .62, .84), (.008, .14, .035), "KeyLight", .002, Matrix.Rotation(-.7, 3, "X"))
    return p


def table(name):
    """Operating table on a cantilever that comes out of a pedestal behind the scanner. Head towards -X, top at .98 m."""
    p = Part(name)
    p.slab((1.55, 0, .47), (.52, .56, .66), "ShellWhite", .06, taper=(.86, .86)); p.slab((1.55, 0, .175), (.74, .78, .07), "FrameGrey", .025)
    p.slab((1.55, 0, .82), (.46, .50, .06), "TrimBlack", .015)
    p.slab((.05, 0, .825), (3.60, .50, .10), "ShellWhite", .030); p.slab((.0, 0, .765), (3.10, .34, .05), "FrameGrey", .015)
    for s in (-1, 1):
        p.slab((.0, s * .335, .865), (3.66, .055, .120), "ShellWhite", .018); p.slab((.0, s * .366, .872), (3.10, .014, .030), "TrimBlack", .004)
        for x in (k * .36 for k in range(-4, 5)):
            p.screw((x, s * .3635, .838), (0, s, 0), .010)
        for x in (-1.5, -.5, .5, 1.3):
            p.slab((x, s * .392, .872), (.09, .05, .055), "Steel", .010); p.drum((x, s * .41, .872), (x, s * .455, .872), .020, "TrimBlack", .006, 20)
    for x, long in ((-1.36, .86), (-.42, .92), (.62, 1.06)):                                             # three steel pads
        p.slab((x, 0, .925), (long, .66, .05), "ShellWhite", .016); p.slab((x, 0, .962), (long - .03, .63, .040), "Chrome", .016); p.slab((x, 0, .984), (long - .20, .47, .016), "Steel", .007)
        p.rail([(x - long / 2 + .05, -.30, .978), (x + long / 2 - .05, -.30, .978), (x + long / 2 - .05, .30, .978), (x - long / 2 + .05, .30, .978), (x - long / 2 + .05, -.29, .978)], .009, "Chrome", .07)
    p.slab((-1.62, 0, .990), (.26, .40, .050), "Rubber", .022)
    for s in (-1, 1):
        p.rail([(-1.10, s * .37, .90), (-1.10, s * .47, .90), (-.40, s * .47, .90), (-.40, s * .37, .90)], .012, "Chrome", .05)
    m = Matrix.Rotation(-math.pi / 2, 3, "Z") @ Matrix.Rotation(-.55, 3, "X")                                 # display at the head end
    p.slab((-1.88, 0, .82), (.12, .16, .08), "Steel", .012); p.slab((-1.98, 0, .74), (.56, .035, .36), "TrimBlack", .010, m)
    p.screen(Vector((-1.98, 0, .74)) + m @ Vector((0, -.0185, 0)), (.52, .325), "Scan", m)
    return p


def joint(p, at, axis, radius, wide, glow=True):
    """Hinge housing: drum, black seams, rings of light and screws on both faces."""
    at, axis = Vector(at), Vector(axis).normalized(); side = axis.orthogonal().normalized()
    p.drum(at - axis * wide / 2, at + axis * wide / 2, radius, "ShellWhite", radius * .22, 48)
    for s in (-1, 1):
        q = axis.to_track_quat("Z", "Y").to_matrix(); face = at + axis * s * wide / 2
        p.revolve([(radius * .70, -.006), (radius * .70, .008), (radius * .62, .008), (radius * .62, -.006)], "LightBlue" if glow else "TrimBlack", at=face, rot=q, sides=24)
        p.drum(face - axis * s * .004, face + axis * s * .016, radius * .56, "ShellWhite", .006, 36); p.drum(face + axis * s * .012, face + axis * s * .026, radius * .24, "Steel", .005, 24)
        for k in range(6):
            a = math.tau * k / 6; d = Matrix.Rotation(a, 3, axis) @ side; p.screw(face + d * radius * .40 + axis * s * .016, axis * s, radius * .07)


def arm(name, turn, points, tool):
    """Ceiling robot. The origin is its foot in the lamp; points are (reach, height) of shoulder, elbow, wrist and tool tip."""
    p = Part(name); m = Matrix.Rotation(turn, 3, "Z"); at = lambda r, z, off=0.0: m @ Vector((r, off, z)); axis = m @ Vector((0, 1, 0))
    (r0, z0), (r1, z1), (r2, z2), (r3, z3) = points
    p.drum(at(r0, .06), at(r0, -.16), .145, "ShellWhite", .02, 48); p.drum(at(r0, -.15), at(r0, -.18), .128, "TrimBlack", .004, 48)
    p.drum(at(r0, -.175), at(r0, z0 + .06), .118, "ShellWhite", .02, 48)
    for k in range(8):
        a = math.tau * k / 8; p.screw(at(r0, -.09) + Vector((math.cos(a), math.sin(a), 0)) * .144, (math.cos(a), math.sin(a), 0), .010)
    p.rail([at(r0 - .12, -.05, .10), at(r0 - .19, -.12, .12), at(r0 - .20, z0 + .05, .13), at(r0 - .10, z0 - .05, .13)], .012, "Rubber", .08)
    joint(p, at(r0, z0), axis, .150, .27)
    for off in (-.095, .095):                                                                         # two shells hold the elbow
        p.limb(at(r0, z0, off), at(r1, z1, off), ((0, .062, .21), (.25, .070, .19), (.75, .058, .14), (1, .052, .15)), axis, "ShellWhite", bow=.03)
    p.limb(at(r0, z0), at(r1, z1), ((0, .10, .10), (1, .10, .08)), axis, "PanelGrey", bow=.02)
    joint(p, at(r1, z1), axis, .108, .27)
    p.limb(at(r1, z1), at(r2, z2), ((0, .125, .165), (.3, .130, .150), (.8, .100, .105), (1, .090, .105)), axis, "ShellWhite", bow=.025)
    way = (at(r2, z2) - at(r1, z1)).normalized(); up = axis.cross(way)
    p.tube([at(r1, z1) + way * t * (at(r2, z2) - at(r1, z1)).length + up * (.092 - .03 * t) + axis * .03 for t in (.10, .2, .4, .6, .8, .92)], .012, "CableOrange", 14)
    for t in (.2, .5, .8):
        for s in (-1, 1):
            p.screw(at(r1, z1).lerp(at(r2, z2), t) + axis * s * (.062 - .012 * t) + up * (.025 * math.sin(math.pi * t)), axis * s, .010)
    joint(p, at(r2, z2), axis, .078, .17); a, b = at(r2, z2), at(r3, z3); way = (b - a).normalized()
    p.drum(a, a.lerp(b, .55), .048, "ShellWhite", .012, 32); p.drum(a.lerp(b, .54), a.lerp(b, .60), .053, "TrimBlack", .006, 32)
    p.drum(a.lerp(b, .60), a.lerp(b, .80), .036, "Steel", .006, 28)
    if tool == "light":
        p.drum(a.lerp(b, .78), b, .105, "ShellWhite", .03, 40); p.drum(b - way * .004, b + way * .006, .082, "LightWhite", .003, 40)
    elif tool == "probe":
        p.drum(a.lerp(b, .80), b, .012, "Chrome", .004, 18); p.drum(b - way * .05, b + way * .012, .017, "LightBlue", .004, 18)
    else:
        q = way.orthogonal().normalized()
        for s in (-1, 1):
            p.limb(a.lerp(b, .80) + q * s * .020, b + q * s * .045, ((0, .022, .022), (.5, .026, .020), (1, .014, .010)), way.cross(q), "Steel", along=6, around=16, bow=.018 * s)
    return p


def monitor(name, kind):
    """Display that hangs from the ceiling below its own light bar. Origin in the ceiling plane, looks along -Y."""
    p = Part(name); lean = Matrix.Rotation(-.14, 3, "X")
    p.drum((0, 0, .02), (0, 0, -.10), .085, "ShellWhite", .02, 36); p.drum((0, 0, -.08), (0, 0, -.60), .026, "Steel", .004, 24)
    for s in (-1, 1):
        p.rail([(s * .07, .02, -.02), (s * .16, .03, -.14), (s * .14, .03, -.34), (s * .03, .02, -.46)], .007, "Rubber", .09)
    p.slab((0, 0, -.64), (.16, .11, .14), "ShellWhite", .025)
    p.slab((0, -.02, -.73), (1.28, .22, .085), "ShellWhite", .025); p.slab((0, -.02, -.695), (1.18, .15, .03), "TrimBlack", .006)
    p.slab((0, -.085, -.776), (1.12, .075, .016), "LightStrip", .004)
    p.slab((0, .015, -1.12), (1.20, .045, .66), "TrimBlack", .010, lean); p.slab((0, .045, -1.12), (.90, .05, .44), "ShellWhite", .016, lean)
    p.screen(Vector((0, .015, -1.12)) + lean @ Vector((0, -.0232, 0)), (1.15, .61), kind, lean)
    for x in (-.45, .45):
        p.slab((x, .02, -.79), (.05, .05, .10), "Steel", .008)
    return p


def rack(name):
    """Open rack against a wall: chrome shelves with a light in every lip, boxes and flasks."""
    p, rng = Part(name), random.Random(8)
    for s in (-1, 1):
        p.slab((s * .97, 0, 1.02), (.06, .50, 2.04), "ShellWhite", .020)
        for z in (.30, 1.02, 1.74):
            p.screw((s * 1.001, -.16, z), (s, 0, 0), .012)
    p.slab((0, .235, 1.02), (1.90, .02, 2.00), "PanelGrey", .004); p.slab((0, 0, .06), (1.90, .46, .12), "FrameGrey", .012)
    for k in range(5):
        z = .14 + k * .455
        p.slab((0, 0, z), (1.88, .46, .024), "Chrome", .006); p.slab((0, -.236, z - .004), (1.88, .012, .034), "Steel", .004)
        if k:
            p.slab((0, .19, z - .020), (1.76, .035, .014), "LightStrip", .003)
        x = -.86
        while k < 4 and x < .70:
            w = rng.uniform(.14, .36); kind = rng.random(); y = rng.uniform(-.06, .02)
            if kind < .55:
                h = rng.uniform(.14, .30); p.slab((x + w / 2, y, z + .012 + h / 2), (w - .02, .30, h), rng.choice(("ShellWhite", "PanelWhite", "PanelGrey")), .014)
                p.slab((x + w / 2, y - .152, z + .012 + h * .72), (w * .55, .008, .022), "TrimBlack", .003); p.label((x + w / 2, y - .1512, z + .012 + h * .32), (min(w * .6, .14), min(w * .6, .14) / 2), rng.choice(("Barcode", "Text", "Number")))
            elif kind < .85:
                w = .16
                for j in range(2):
                    c = (x + .04 + j * .08, y - .05 + j * .04); p.drum((*c, z + .012), (*c, z + .20), .032, "Steel" if j else "ShellWhite", .010, 26); p.drum((*c, z + .195), (*c, z + .225), .020, "CableOrange" if j else "TrimBlack", .004, 20)
            x += w + rng.uniform(.01, .06)
    return p


def rail(name):
    """Hand rail, two metres long."""
    p = Part(name)
    p.rail([(-.92, 0, 0), (-.92, 0, 1.02), (.92, 0, 1.02), (.92, 0, 0)], .024, bend=.12); p.rail([(-.90, 0, .56), (.90, 0, .56)], .014)
    for x in (-.92, .92):
        p.drum((x, 0, 0), (x, 0, .035), .062, "Steel", .008, 32); p.slab((x, 0, .56), (.07, .06, .07), "ShellWhite", .012)
    p.slab((0, 0, 1.02), (.50, .058, .058), "Rubber", .018)
    return p


def bench(name):
    """Low plinth along a wall with a strip of light under its lip."""
    p = Part(name); p.slab((0, 0, .15), (1.996, .60, .30), "PanelWhite", .045); p.slab((0, -.02, .318), (1.90, .46, .03), "Steel", .010); p.slab((0, -.296, .20), (1.70, .02, .05), "LightStrip", .004)
    for x in (-.86, .86):
        p.screw((x, -.301, .10), (0, -1, 0), .012)
    return p


def floor_light(name):
    p = Part(name); p.slab((0, 0, .005), (1.60, .20, .022), "Steel", .006); p.slab((0, 0, .012), (1.50, .115, .016), "LightStrip", .004); return p


def trolley(name):
    """Instrument trolley with trays, drawers and a few instruments."""
    p, rng = Part(name), random.Random(4)
    p.slab((0, 0, .50), (.62, .46, .56), "ShellWhite", .035); p.slab((0, 0, .815), (.72, .54, .030), "Steel", .012)
    for k in range(3):
        p.slab((0, -.236, .32 + k * .175), (.54, .025, .155), "PanelWhite", .010); p.rail([(-.14, -.25, .34 + k * .175), (-.14, -.285, .34 + k * .175), (.14, -.285, .34 + k * .175), (.14, -.25, .34 + k * .175)], .008, "Chrome", .025)
    p.label((.18, -.2495, .73), (.12, .06), "Barcode")
    p.rail([(-.33, -.24, .83), (-.33, -.24, .90), (.33, -.24, .90), (.33, -.24, .83)], .008, "Chrome", .03); p.rail([(-.33, .24, .83), (-.33, .24, .90), (.33, .24, .90), (.33, .24, .83)], .008, "Chrome", .03)
    for i in range(9):
        x = -.26 + i * .062; p.drum((x, -.13, .838), (x + rng.uniform(-.01, .01), .02 + rng.uniform(0, .06), .838), .007, "Chrome", .002, 12); p.drum((x, -.14, .838), (x, -.08, .838), .009, "Steel" if i % 3 else "CableOrange", .002, 12)
    p.drum((.20, .15, .83), (.20, .15, .93), .045, "ShellWhite", .012, 28); p.drum((.09, .16, .83), (.09, .16, .90), .035, "Steel", .008, 28)
    for x in (-.26, .26):
        for y in (-.18, .18):
            p.drum((x, y, .22), (x, y, .10), .018, "Steel", .004, 16); p.drum((x - .018, y, .052), (x + .018, y, .052), .052, "Rubber", .012, 28); p.drum((x - .022, y, .052), (x + .022, y, .052), .026, "Steel", .004, 20)
    return p


def stool(name):
    p = Part(name); p.drum((0, 0, .60), (0, 0, .67), .19, "Rubber", .030, 48); p.drum((0, 0, .575), (0, 0, .605), .175, "ShellWhite", .010, 48); p.drum((0, 0, .10), (0, 0, .58), .026, "Chrome", .004, 28); p.drum((0, 0, .30), (0, 0, .40), .038, "ShellWhite", .008, 28)
    for k in range(5):
        a = math.tau * k / 5; d = Vector((math.cos(a), math.sin(a), 0)); p.limb(Vector((0, 0, .115)), d * .27 + Vector((0, 0, .085)), ((0, .055, .050), (1, .036, .026)), Vector((0, 0, 1)).cross(d), "Chrome", around=20, along=4)
        s = d.cross(Vector((0, 0, 1))); p.drum(d * .27 + Vector((0, 0, .036)) - s * .016, d * .27 + Vector((0, 0, .036)) + s * .016, .036, "Rubber", .008, 24)
    return p


def make():
    """Every mesh of the room by its asset name."""
    return [tile("SM_Room_Floor", "FloorGloss", .10), ceiling("SM_Room_Ceiling"), lockers("SM_Room_WallLockers"), cabinets("SM_Room_WallCabinets"),
            console("SM_Room_WallConsoleA", "Vitals", "Grid"), console("SM_Room_WallConsoleB", "Scan", "Orbit"), bright("SM_Room_WallBright"), door("SM_Room_WallDoor"),
            column("SM_Room_Column"), platform("SM_Room_Platform"), lamp("SM_Room_Lamp"), scan_ring("SM_Room_ScanRing"), table("SM_Room_Table"),
            arm("SM_Room_ArmLight", math.radians(200), ((0, -.42), (.95, -.62), (1.35, -1.55), (1.15, -1.86)), "light"),
            arm("SM_Room_ArmProbe", math.radians(-28), ((0, -.42), (.78, -1.28), (.10, -2.12), (-.30, -2.30)), "probe"),
            arm("SM_Room_ArmGrip", math.radians(100), ((0, -.42), (.62, -1.05), (1.45, -1.02), (1.72, -1.26)), "grip"),
            monitor("SM_Room_MonitorA", "Vitals"), monitor("SM_Room_MonitorB", "Scan"), monitor("SM_Room_MonitorC", "Orbit"),
            rack("SM_Room_Rack"), rail("SM_Room_Rail"), bench("SM_Room_Bench"), floor_light("SM_Room_FloorLight"), trolley("SM_Room_Trolley"), stool("SM_Room_Stool")]


# Where everything stands: mesh, (x, y, z) in metres, yaw in degrees. Shared by the preview and the scene of the engine.
def layout():
    places = []
    for i in range(7):
        for j in range(5):
            x, y = -6 + 2 * i, -4 + 2 * j
            places += [("SM_Room_Floor", (x, y, 0), 0), ("SM_Room_Ceiling", (x, y, TALL), 0)]
    back = ("WallLockers", "WallLockers", "WallCabinets", "WallBright", "WallDoor", "WallCabinets", "WallLockers")       # y = +5
    front = ("WallBright", "WallCabinets", "WallLockers", "WallBright", "WallLockers", "WallCabinets", "WallBright")      # y = -5
    right = ("WallBright", "WallConsoleA", "WallConsoleB", "WallConsoleA", "WallCabinets")                                # x = +7
    left = ("WallCabinets", "WallBright", "WallDoor", "WallLockers", "WallBright")                                        # x = -7
    places += [(f"SM_Room_{m}", (-6 + 2 * i, 5, 0), 0) for i, m in enumerate(back)] + [(f"SM_Room_{m}", (6 - 2 * i, -5, 0), 180) for i, m in enumerate(front)]
    places += [(f"SM_Room_{m}", (7, 4 - 2 * i, 0), -90) for i, m in enumerate(right)] + [(f"SM_Room_{m}", (-7, -4 + 2 * i, 0), 90) for i, m in enumerate(left)]
    places += [("SM_Room_Column", at, 0) for at in ((-2.0, 4.0, 0), (4.6, 4.0, 0), (-5.6, -4.0, 0), (4.6, -4.0, 0))]
    places += [("SM_Room_Lamp", (0, 0, TALL), 0), ("SM_Room_Platform", (0, 0, 0), 0), ("SM_Room_ScanRing", (.75, 0, .0), 0), ("SM_Room_Table", (0, 0, 0), 0)]
    drop = TALL - .50
    places += [("SM_Room_ArmLight", (-1.9, 1.55, drop), 0), ("SM_Room_ArmProbe", (1.15, -1.62, drop), 0), ("SM_Room_ArmGrip", (1.9, 1.55, drop), 0)]
    places += [("SM_Room_MonitorA", (-.2, 3.5, TALL), 0), ("SM_Room_MonitorB", (5.4, 1.4, TALL), -75), ("SM_Room_MonitorC", (5.4, -1.6, TALL), -105), ("SM_Room_MonitorB", (2.4, -3.6, TALL), 170)]
    places += [("SM_Room_Bench", (x, 4.55, 0), 0) for x in (-6, -4)] + [("SM_Room_Rail", (x, 3.95, 0), 0) for x in (-5.9, -3.9)]
    places += [("SM_Room_Rack", (0.0, 4.66, 0), 0), ("SM_Room_Rail", (1.2, -3.7, 0), 0), ("SM_Room_Rail", (-2.75, -3.45, 0), 28)]
    places += [("SM_Room_FloorLight", at, turn) for at, turn in (((-4.2, 2.6, 0), 0), ((-2.2, 2.6, 0), 0), ((1.4, 2.6, 0), 0), ((3.4, 2.6, 0), 0), ((-2.2, -2.6, 0), 0), ((.0, -2.6, 0), 0), ((2.2, -2.6, 0), 0))]
    places += [("SM_Room_Trolley", (2.0, 1.95, 0), 165), ("SM_Room_Stool", (5.7, 1.3, 0), 0), ("SM_Room_Stool", (5.65, -.8, 0), 40), ("SM_Room_Trolley", (-1.2, 1.9, 0), -20)]
    return places


CAMERAS = {"wide": ((-4.55, -3.05, 1.98), (.55, .35, 1.62), 84), "table": ((-3.1, 1.9, 1.55), (.4, -.1, 1.15), 62), "consoles": ((1.6, 2.2, 1.6), (6.2, -.6, 1.6), 72), "lamp": ((-2.6, -2.3, 1.0), (.4, .4, 3.3), 80)}


def steps():
    for p in make():
        p.finish(); yield
