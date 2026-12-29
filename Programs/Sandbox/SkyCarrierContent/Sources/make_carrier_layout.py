"""Writes Programs/Sandbox/Private/SkyCarrierLayout.h: where scenes place the lift fans and the parked aircraft.

The Blender stages own the numbers. Set ROCKS_CLANG_FORMAT to the project's clang-format, then run it with Blender's Python, no window needed:
    blender --background --factory-startup --python make_carrier_layout.py
"""
import json
import math
import os
import pathlib
import struct
import subprocess
import sys

HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.dont_write_bytecode = True

import stage_airframe as ship
import stage_crew as crew
import stage_drones as drones
import stage_emblem as emblem
import stage_fighter as fighter
import stage_lifter as lifter
import stage_lifter_rig as lifter_rig
import split_glass
import split_ship
import turret_limits

# The flame starts this far inside the ring of petals: at the lip it would hang behind the engine.
FLAME_INSET = .30
# Wheels carry weight: the tyres sink this far into the deck, which hides the line of light under a round tyre.
SETTLE = .015
MAIN_WHEEL_X, NOSE_WHEEL_X = -1.9, 5.3
OUT = HERE.parents[1] / "Private" / "SkyCarrierLayout.h"


def number(v):
    text = f"{v:.2f}".rstrip("0").rstrip(".")
    return ("0" if text in ("-0", "") else text) + ("" if "." in text else ".0") + "f"


def point(x, y, z):
    """Blender metres (right-handed, Z up) to engine centimetres: glTF export and import together mirror Y."""
    return ", ".join(number(v * 100) for v in (x, -y, z))


def slot_of(mesh, material):
    """Slot of a material in an exported mesh: the importer keeps the order of the materials in the file."""
    data = (HERE / "Export" / f"{mesh}.glb").read_bytes()
    size = struct.unpack("<I", data[12:16])[0]
    return [m["name"] for m in json.loads(data[20:20 + size])["materials"]].index(material)


def table(kind, name, rows):
    body = "\n".join(f"    {{{r}}}," for r in rows)
    return f"inline constexpr {kind} {name}[] = {{\n{body}\n}};\n"


def parked_fighter(x, y, heading):
    """The nose wheel of a fighter on a launch rail stands on the rail and its main wheels on the deck."""
    on_rail = heading == 0 and abs(abs(y) - ship.RAIL_Y) < ship.RAIL_WIDTH / 2
    pitch = math.atan2(ship.RAIL_TOP, NOSE_WHEEL_X - MAIN_WHEEL_X) if on_rail else 0.0
    return f"{point(x, y, -MAIN_WHEEL_X * math.tan(pitch) - SETTLE)}, {number(math.degrees(pitch))}, {number(-heading)}"


def emblem_row(middle, size, depth, along, up):
    """Decal space: X looks into the plate, Z is the right and Y the bottom of the picture. Pitch, yaw and roll as in the engine."""
    engine = lambda v: (v[0], -v[1], v[2])
    dot = lambda a, b: sum(p * q for p, q in zip(a, b))
    x, y = engine(along), tuple(-c for c in engine(up))
    z = (x[1] * y[2] - x[2] * y[1], x[2] * y[0] - x[0] * y[2], x[0] * y[1] - x[1] * y[0])
    upright = math.hypot(x[0], x[1])
    yaw = math.atan2(x[1], x[0]) if upright > 1e-4 else 0.0
    side = (-math.sin(yaw), math.cos(yaw), 0.0)
    angles = math.atan2(x[2], upright), yaw, math.atan2(dot(z, side), dot(y, side))
    return ", ".join([point(*middle)] + [number(math.degrees(a)) for a in angles] + [number(size * 50), number(depth * 100)])


def joint_tables(joints, rams, stem, channels):
    """Rows of the moving parts, each after its parent. The mirror of Y turns an axis of rotation into its opposite, except along Y."""
    index, rows = {j.name: i for i, j in enumerate(joints)}, []
    for j in joints:
        assert j.parent is None or index[j.parent] < index[j.name], j.name
        channels.setdefault(j.channel, len(channels))
        at = j.pivot - (joints[index[j.parent]].pivot if j.parent else j.pivot * 0)
        rows.append(f'"{stem}_{j.name}", {index[j.parent] if j.parent else -1}, {{{point(*at)}}}, {{{-j.axis.x:.5f}f, {j.axis.y:.5f}f, {-j.axis.z:.5f}f}}, {number(j.turn)}, {{{point(*j.slide)}}}, SkyCarrierChannel::{j.channel}')
    ram_rows = []
    for r in rams:
        rod = f'"{stem}_{r.rod}"' if r.rod else "nullptr"
        ram_rows.append(f'"{stem}_{r.sleeve}", {rod}, {{{point(*r.a)}}}, {index[r.joint]}, {{{point(*(r.b - joints[index[r.joint]].pivot))}}}')
    return rows, ram_rows


def main():
    channels = {}
    lifter_joints, lifter_rams = joint_tables(*lifter_rig.table()[:2], "SM_AssaultLifter", channels)
    fighter_joints, _ = joint_tables(fighter.table()[0], [], "SM_CarrierFighter", channels)
    fans = []
    for x, y, r in ship.FANS:
        upper, lower, size, lower_size = ship.rotor_levels(x, y, r)
        for side in (1, -1):
            fans.append(f"{point(x, side * y, upper)}, {number(lower * 100)}, {size:.4f}f, {lower_size:.4f}f")
    parked = [parked_fighter(*spot) for spot in fighter.PARKED]
    recon = [f"{point(x, y, -SETTLE)}, 0.0f, {number(-a)}" for x, y, z, a in drones.RECON_AT if z == 0]
    strike = [f"{point(x, y, 0)}, 0.0f, {number(-a)}" for x, y, z, a in drones.STRIKE_AT if z == 0]
    lifters = [f"{point(x, y, -SETTLE)}, 0.0f, {number(-a)}" for x, y, a in lifter.PARKED]
    crew_spots = [f"{number(x * 100)}, {number(y * 100)}, {number(yaw)}, {size:.3f}f" for x, y, yaw, size in crew.SPOTS]
    lifter_fans = [f"{point(x, side * y, lifter.FAN_UPPER)}, {number(lifter.FAN_LOWER * 100)}, {r / 7 * .985:.4f}f, {r / 7 * .985:.4f}f" for x, y, r in lifter.FANS for side in (1, -1)]
    turrets = [f"{point(x, y, z)}, {number(size)}, {number(-math.degrees(heading))}, {'true' if up < 0 else 'false'}" for x, y, z, up, size, heading in ship.TURRETS]
    aircraft = [(mesh, x, y, 0, math.radians(a)) for mesh, spots in (
        ("SM_CarrierFighter", fighter.PARKED), ("SM_AssaultLifter", lifter.PARKED),
        ("SM_ReconDrone", [(x, y, a) for x, y, z, a in drones.RECON_AT if z == 0]),
        ("SM_StrikeDrone", [(x, y, a) for x, y, z, a in drones.STRIKE_AT if z == 0])) for x, y, a in spots]
    aircraft += [(mesh + split_glass.SUFFIX, *at) for mesh, *at in aircraft if mesh in split_glass.GLAZED]
    limits = turret_limits.limits(ship.TURRETS, aircraft)
    turrets = [f"{row}, {number(low)}, {number(high)}, {{{', '.join(number(v) for v in lowest)}}}" for row, (low, high, lowest) in zip(turrets, limits)]
    emblems = [emblem_row(*place) for place in emblem.PLACES]
    nozzles = [point(x, side * y, z) for x, y, z in ship.main_nozzles() for side in (1, -1)]
    text = f"""#pragma once

// Generated by Programs/Sandbox/SkyCarrierContent/Sources/make_carrier_layout.py — do not edit.
// Placement of the sky carrier demo (Docs/Design/SkyCarrierDemo.ko.md).
// Carrier space, centimetres, +X is the bow.

namespace sandbox {{

// One lift duct: both rotors share the axis and turn against each other. The scales are uniform.
struct SkyCarrierFan {{
    float x;
    float y;
    float upperZ;
    float lowerZ;
    float upperScale;
    float lowerScale;
}};

// A deck hand: the clip stands at its own origin and faces +Y. Roles: shooter, director, final checker.
struct SkyCarrierCrewSpot {{
    float x;
    float y;
    float yaw;
    float scale;
}};

// Origin of an aircraft on the deck, its pitch and its heading in degrees.
struct SkyCarrierSpot {{
    float x;
    float y;
    float z;
    float pitch;
    float yaw;
}};

// Twin gun turret: where its house turns, its uniform scale and its heading at rest in degrees. A hanging one is under
// the belly, upside down. It turns from its rest between turnFrom and turnTo degrees, and its barrels stay above lowest: one
// elevation every ten degrees from -180, straight in between (turret_limits.py measures them against the hull, the parked
// aircraft and the turrets next to it).
struct SkyCarrierTurret {{
    float x;
    float y;
    float z;
    float scale;
    float yaw;
    bool hangs;
    float turnFrom;
    float turnTo;
    float lowest[37];
}};

// Squadron emblem: a decal on a plate of the hull, its direction in degrees, half its size and half the depth of its box.
struct SkyCarrierEmblem {{
    float x;
    float y;
    float z;
    float pitch;
    float yaw;
    float roll;
    float extent;
    float depth;
}};

struct SkyCarrierOffset {{
    float x;
    float y;
    float z;
}};

// What moves a joint. Control surfaces are 1 at full travel with the trailing edge down, rudders with it to port.
enum class SkyCarrierChannel {{
    {(chr(10) + "    ").join(c + "," for c in channels)}
    Count
}};

// Moving part of an aircraft: its mesh, the row of its parent (-1: the airframe), its pivot from the pivot of the parent, and
// how it turns (degrees about the axis) and slides at the full value of its channel.
struct SkyCarrierJoint {{
    const char* mesh;
    int parent;
    SkyCarrierOffset pivot;
    SkyCarrierOffset axis;
    float turn;
    SkyCarrierOffset slide;
    SkyCarrierChannel channel;
}};

// Hydraulic ram: a sleeve on the airframe and a rod on a joint that point at each other along +X. No rod: only the sleeve.
struct SkyCarrierRam {{
    const char* sleeve;
    const char* rod;
    SkyCarrierOffset anchor;
    int joint;
    SkyCarrierOffset end;
}};

// The hull is drawn in this many meshes at one origin: SM_SkyCarrier_Part00 and up (split_ship.py).
inline constexpr int SkyCarrierShipParts = {len(list(split_glass.OUT.glob(split_ship.PART + "*.glb")))};

{table("SkyCarrierFan", "SkyCarrierFans", fans)}
{table("SkyCarrierSpot", "SkyCarrierParkedFighters", parked)}
// The fighter of this spot is not parked: the starboard catapult launches it.
inline constexpr int SkyCarrierCatapultFighter = {crew.CATAPULT_FIGHTER};

{table("SkyCarrierCrewSpot", "SkyCarrierCrewSpots", crew_spots)}
{table("SkyCarrierSpot", "SkyCarrierParkedLifters", lifters)}
{table("SkyCarrierSpot", "SkyCarrierParkedReconDrones", recon)}
{table("SkyCarrierSpot", "SkyCarrierParkedStrikeDrones", strike)}
{table("SkyCarrierTurret", "SkyCarrierTurrets", turrets)}
{table("SkyCarrierEmblem", "SkyCarrierEmblems", emblems)}
// The barrels tilt about this point of the turret house, before its scale.
inline constexpr SkyCarrierOffset SkyCarrierTurretTrunnion = {{{point(*ship.TRUNNION)}}};

// Main drive nozzles of the ship and of a fighter, where the flames start.
{table("SkyCarrierOffset", "SkyCarrierMainNozzles", nozzles)}
{table("SkyCarrierOffset", "SkyCarrierFighterNozzles", [point(-7.15, y, 1.955) for y in (-.74, .74)])}
// Lift fans and nozzles of an assault lifter, and the eyes of its left pilot, in its own space.
{table("SkyCarrierFan", "SkyCarrierLifterFans", lifter_fans)}
{table("SkyCarrierOffset", "SkyCarrierLifterNozzles", [point(lifter.NOZZLE_X + FLAME_INSET, side * lifter.NACELLE_Y, lifter.NACELLE_Z) for side in (1, -1)])}
{table("SkyCarrierJoint", "SkyCarrierLifterJoints", lifter_joints)}
{table("SkyCarrierRam", "SkyCarrierLifterRams", lifter_rams)}
{table("SkyCarrierJoint", "SkyCarrierFighterJoints", fighter_joints)}
inline constexpr SkyCarrierOffset SkyCarrierLifterEye = {{{point(*lifter.EYE)}}};
// Material slots of the head-up display (SM_AssaultLifter_Glass) and of the instrument screens (SM_AssaultLifter_Body).
inline constexpr int SkyCarrierLifterHudSlot = {slot_of("SM_AssaultLifter_Glass", "HudGlass")};
inline constexpr int SkyCarrierLifterScreenSlot = {slot_of("SM_AssaultLifter_Body", "CockpitDisplay")};

// Shaft of the pusher propeller (turns about X) in reconnaissance drone space.
inline constexpr SkyCarrierOffset SkyCarrierReconPropeller = {{{point(*drones.RECON_PROPELLER)}}};

// Rotor hubs (turn about Z) in strike drone space.
{table("SkyCarrierOffset", "SkyCarrierStrikeRotors", [point(*p) for p in drones.STRIKE_ROTORS])}
}} // namespace sandbox
"""
    OUT.write_text(text, encoding="utf-8", newline="\n")
    subprocess.run([os.environ["ROCKS_CLANG_FORMAT"], "-i", str(OUT)], check=True)
    print("wrote", OUT)


main()
