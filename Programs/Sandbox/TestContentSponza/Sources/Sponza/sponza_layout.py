"""Where every piece of the courtyard stands, its lights and its points of view (Docs/Design/Ignis 13.3.2).

Metres, +Z up, X along the courtyard, right handed (Blender). Reads without Blender. A piece of a side has its origin in the
middle of its bay on the line of the columns, local +Y points away from the courtyard. A corner piece covers local +X +Y.
"""

BAY = 3.2
LONG, SHORT = 8, 3                                      # bays of the sides
HALF_X, HALF_Y = BAY * LONG / 2, BAY * SHORT / 2        # the lines of the columns
DEPTH = 4.2                                             # from the columns to the outer wall
WALL = .5                                               # thickness of the outer wall
COURT = -.15                                            # the paving lies one step below the arcade
SPRING, FLOOR, TOP = 3.0, 5.0, 4.4                      # arches of the lower storey, floor of the gallery, height of the gallery
UPPER = FLOOR + TOP                                     # foot of the wall above the gallery
CROWN = 3.0                                             # height of that wall

# Sides: name, the middle of the side, the yaw in degrees and the number of bays.
SIDES = (("north", (0, HALF_Y), 0, LONG), ("south", (0, -HALF_Y), 180, LONG), ("east", (HALF_X, 0), -90, SHORT), ("west", (-HALF_X, 0), 90, SHORT))
CORNERS = (((HALF_X, HALF_Y), 0), ((-HALF_X, HALF_Y), 90), ((-HALF_X, -HALF_Y), 180), ((HALF_X, -HALF_Y), -90))
# Along the bays of a side.
DOORS = {"north": (2, 5), "south": (1, 4, 6), "east": (1,), "west": (1,)}
UPPER_DOORS = {"north": (1, 3, 6), "south": (2, 5), "east": (0, 2), "west": (1,)}
# side: bay: (mesh, cloth)
CURTAINS = {"north": {1: ("Curtain", "Red"), 2: ("CurtainTied", "Red"), 4: ("Curtain", "Green"), 6: ("Curtain", "Blue")},
            "south": {0: ("CurtainTied", "Blue"), 2: ("Curtain", "Green"), 3: ("CurtainTied", "Green"), 5: ("Curtain", "Red"), 7: ("CurtainTied", "Red")}}
CLOTHS = ("Red", "Green", "Blue")


def turn(yaw, x, y):
    return {0: (x, y), 90: (-y, x), 180: (-x, -y), -90: (y, -x)}[yaw]


def layout():
    """(mesh, (x, y, z), yaw, cloth or None, movable) of every piece."""
    out = []

    def put(mesh, at, yaw=0, cloth=None, movable=False):
        out.append((f"SM_Sponza_{mesh}", tuple(round(v, 4) for v in at), yaw, cloth, movable))

    for name, (mx, my), yaw, bays in SIDES:
        def side(mesh, along, z=0.0, out_by=0.0, cloth=None):
            dx, dy = turn(yaw, along, out_by); put(mesh, (mx + dx, my + dy, z), yaw, cloth)

        for i in range(bays):
            x = (i - (bays - 1) / 2) * BAY
            side("ArchLower", x); side("VaultLower", x); side("FloorLower", x)
            side("WallLowerDoor" if i in DOORS[name] else "WallLower", x)
            side("FloorUpper", x, FLOOR); side("Balustrade", x, FLOOR); side("ArchUpper", x, FLOOR); side("CeilingUpper", x, FLOOR)
            side("WallUpperDoor" if i in UPPER_DOORS[name] else "WallUpper", x, FLOOR)
            side("WallTop", x, UPPER); side("WallAttic", x, UPPER); side("Roof", x, UPPER + CROWN)
            if i in CURTAINS.get(name, {}):
                mesh, cloth = CURTAINS[name][i]; side(mesh, x, 0, 0, cloth)
        for i in range(bays + 1):
            x = (i - bays / 2) * BAY; side("RibLower", x)
            if 0 < i < bays:
                side("ColumnLower", x); side("ColumnUpper", x, FLOOR)
        for i in range(0, bays, 2):                      # lanterns of the arcade and of the gallery
            side("Lantern", (i - (bays - 1) / 2) * BAY, 3.55, DEPTH / 2 + .15); side("Lantern", (i - (bays - 1) / 2) * BAY, FLOOR + 3.2, DEPTH / 2)
    for (x, y), yaw in CORNERS:
        for mesh, z in (("CornerLower", 0), ("VaultCorner", 0), ("FloorLowerCorner", 0), ("WallLowerCorner", 0), ("CornerUpper", FLOOR), ("FloorUpperCorner", FLOOR),
                        ("CeilingUpperCorner", FLOOR), ("WallUpperCorner", FLOOR), ("CornerTop", UPPER), ("WallAtticCorner", UPPER), ("RoofCorner", UPPER + CROWN)):
            put(mesh, (x, y, z), yaw)
    for i in range(LONG):
        for j in range(SHORT):
            put("CourtFloor", ((i - (LONG - 1) / 2) * BAY, (j - (SHORT - 1) / 2) * BAY, COURT))
    put("Well", (3.2, 0, COURT))
    for x, y in ((-9.6, 3.55), (-3.2, 3.55), (3.2, 3.55), (9.6, 3.55), (-6.4, -3.55), (0, -3.55), (6.4, -3.55)):
        put("Planter", (x, y, COURT), int(x * 10) % 4 * 90 - 90)
    for x, y in ((-14.9, 6.9), (14.9, -6.9)):
        put("Planter", (x, y, 0))
    # Moving things: they have no lightmap and take the volume lightmap.
    for x, y, z in MOVERS:
        put("Ball", (x, y, z), movable=True)
    put("Planter", (-8.3, -1.3, COURT), 90, movable=True)
    return out


BALL = .32
# In the sun, beside the red curtain, deep in the arcade, on the gallery.
MOVERS = ((-4.2, .9, COURT + BALL), (-6.4, 5.75, BALL), (-1.6, 7.4, BALL), (-5.0, -6.2, FLOOR + BALL), (.6, -1.9, COURT + BALL))
SUN = dict(elevation=60.0, azimuth=35.0, lux=75000.0, colour=(1.0, .955, .88), angle=.5357)   # azimuth: the way the light travels, from +X to +Y
LAMP = dict(candela=60.0, colour=(1.0, .72, .42), radius=.05)
# name: (eye, target, horizontal field of view in degrees)


def reflections():
    """(middle, half of the size) of the boxes that catch reflections: the courtyard, then both storeys of the four sides."""
    out = [((0, 0, (UPPER + CROWN + COURT) / 2), (HALF_X, HALF_Y, (UPPER + CROWN - COURT) / 2))]
    for z, height in ((0, FLOOR), (FLOOR, TOP)):
        for s in (1, -1):                                # the long sides take the corners
            out.append(((0, s * (HALF_Y + DEPTH / 2), z + height / 2), (HALF_X + DEPTH, DEPTH / 2, height / 2)))
            out.append(((s * (HALF_X + DEPTH / 2), 0, z + height / 2), (DEPTH / 2, HALF_Y, height / 2)))
    return out


CAMERAS = {
    "Courtyard": ((-12.0, -1.2, 1.55), (4.0, .9, 3.9), 90),
    "Arcade": ((-14.6, 7.15, 1.65), (2.0, 6.35, 2.05), 90),
    "Gallery": ((-11.6, -5.9, 6.75), (3.0, 1.6, 3.6), 90),
    "Detail": ((-7.6, 2.3, 1.75), (-4.6, 5.3, 2.15), 90),
}
