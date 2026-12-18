"""Generates Plume engine script sources from the UE 5.8 Niagara graphs (Docs/Design/Plume 06.12.18 PU4f2e).

Usage: python -I generate_library.py <Niagara content dir> [--dry] [--import <RocksCommandlet.exe>] [path ...]

<Niagara content dir> is the UE clone's Engine/Plugins/FX/Niagara/Content with its packages fetched (the clone
keeps them in gitdeps: run fetch_niagara_content.py first). Each script listed in SCRIPTS (or only the given
paths, e.g. Functions/RandomPointInBox) is read with uasset_reader, converted with ue2plume and written to
Engine/SourceArt/Plume/<path>.rplumescript. Callees are read from the sources already written, so the table
lists callees first. --dry converts and prints the node and edge counts without writing.

Asset and version ids come from Engine/Source/Runtime/Plume/Public/Plume/PlumeEngineScriptIds.h, never from a
local file: a script that has no table row stops the run and prints fresh ids to add to the header.

--import re-creates Engine/Content/Plume/<path>.rasset with the commandlet asset-import (06.12.13) in a
temporary project, with the fixed asset id.
"""

import re
import subprocess
import sys
import tempfile
import uuid
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
ENGINE = ROOT / "Engine"
IDS_HEADER = ENGINE / "Source" / "Runtime" / "Plume" / "Public" / "Plume" / "PlumeEngineScriptIds.h"
sys.path.insert(0, str(HERE))
from uasset_reader import read_exports  # noqa: E402
from ue2plume import ConvertError, convert  # noqa: E402

SHAPE_DOC = "Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.18-ShapeLocation.ko.md PU4f2e"
SHAPE_HEADER = "Shape Location library function, converted from the UE graph"
MODULE_DOC = "Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.19-ShapeLocationModule.ko.md PU4f2f"
MODULE_HEADER = "spawn location on a shape primitive, converted from the UE graph"
UPDATE_DOC = "Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.20-UpdateForceModules.ko.md PU4f3b"
UPDATE_HEADER = "particle update solver function, converted from the UE graph"
MATH_HEADER = "unit conversion math function, converted from the UE graph"
PROJECT_FILE = '{\n  "fileVersion": 1,\n  "engineVersion": "0.1",\n  "plugins": []\n}\n'

# path: UE content path under /Niagara (= Rocks /Engine/Plume path). source: the script source export of the
# version the step copies. minor: version.minor. mask: moduleUsageMask. visibility: libraryVisibility (default
# Library). The rest are UE version metadata.
SCRIPTS = [
    # 갱신 해석기 함수(06.12.20 PU4f3b).
    {"path": "Functions/Drag/DragVelocity", "source": "NiagaraScriptSource_0", "minor": 0, "mask": 248,
     "visibility": "Unexposed", "doc": UPDATE_DOC, "header": UPDATE_HEADER},
    {"path": "Functions/Math/CentimeterMeterConversion", "source": "NiagaraScriptSource_0", "minor": 0, "mask": 3,
     "category": "Math", "keywords": "Centimeters meters convert units cm m",
     "description": "This function converts meters to centimeters and centimeters to meters.",
     "doc": UPDATE_DOC, "header": MATH_HEADER},
    {"path": "Functions/IsolateLongestVectorComponent", "source": "NiagaraScriptSource_0", "minor": 0,
     "mask": 1, "category": "Vectors",
     "description": "Tkes a vector as an input, isolates the longest component of that vector, and zeroes out the other two components while maintaining the original magnitude"},
    {"path": "Functions/NormalizedExecutionIndex", "source": "NiagaraScriptSource_1", "minor": 1, "mask": 504,
     "description": "Takes the script execution count and divides it by the Exec Index to return a 0-1 value for all the particles on that script execution\n\nBy default, the range is Inclusive, meaning the normalized range includes 1. In some cases, making the range exclusive of 1 can be desirable, for instance when feeding a periodic function."},
    {"path": "Functions/ParametricTorus", "source": "NiagaraScriptSource_0", "minor": 0, "mask": 249,
     "category": "Shapes"},
    {"path": "Functions/ParametricTorusKnot", "source": "NiagaraScriptSource_0", "minor": 0, "mask": 249,
     "category": "Shapes"},
    {"path": "Functions/PolarToCartesianCoordinates", "source": "NiagaraScriptSource_0", "minor": 0, "mask": 1,
     "category": "Coordinate Spaces", "keywords": "Coordinates, conversions, coords, polar, cylindrical, cylinder",
     "description": "Converts Polar Space coordinates to cartesian. Also provides the derivatives(tangents)."},
    {"path": "Functions/RandomPointInBox", "source": "NiagaraScriptSource_1", "minor": 1, "mask": 249},
    {"path": "Functions/Rotation/RotateVector2D", "source": "NiagaraScriptSource_0", "minor": 0, "mask": 249},
    {"path": "Functions/SphericalToCartesianCoordinates", "source": "NiagaraScriptSource_0", "minor": 0, "mask": 1,
     "description": "Generates Cartesian Coordinates from a spherical coordinate using normalized 0-1 angles, or radians.\n\nBy default, uses \nX = Cos(a) * Cos(p)\nY = Sin(a) * Cos(p)\nZ = Sin(p)\n\nToggling \"Use Polar Coordinate Form\"\nX = Cos(a) * Sin(a)\nY = Sin(p) * Sin(a)\nZ = Cos(a)"},
    {"path": "Functions/V2/RemapRange", "source": "NiagaraScriptSource_0", "minor": 0, "mask": 7,
     "category": "Utility", "description": "Remaps an input value from the input range to the output range."},
    # UE Modules/ 폴더의 함수(usage Function — 06.12.20 PU4f3b).
    {"path": "Modules/Solvers/ApplyRotationVector", "source": "NiagaraScriptSource_0", "minor": 0, "mask": 249,
     "category": "Rotation", "keywords": "Rotation update velocity rate",
     "description": "Converts a Rotational Velocity vector into a quat and multiplies it against the existing orientation quat. ",
     "doc": UPDATE_DOC, "header": UPDATE_HEADER},
    # 모듈(06.12.19 PU4f2f): 노출 1.1의 소스는 NiagaraScriptSource_0이다.
    {"path": "Modules/Spawn/Location/V2/ShapeLocation", "source": "NiagaraScriptSource_0", "minor": 1, "mask": 248,
     "role": "Module", "suggested": True, "category": "Location",
     "keywords": "Sphere Cylinder Ring Torus Knot Disc Disk Cone Plane Box",
     "description": "Spawn particles using number of different shape primitives",
     "doc": MODULE_DOC, "header": MODULE_HEADER},
]


def guid_text(high, low):
    digits = high + low
    return f"{digits[0:8]}-{digits[8:12]}-{digits[12:16]}-{digits[16:20]}-{digits[20:32]}"


def load_ids():
    """/Engine/Plume path → (asset id, version id) from the engine script id table."""
    text = IDS_HEADER.read_text(encoding="utf-8")
    assets = {name: guid_text(high, low) for name, high, low in re.findall(
        r"PlumeEngineScript(\w+)Id\{\s*Guid\{0x([0-9a-f]{16})ull,\s*0x([0-9a-f]{16})ull\}\}", text)}
    versions = {name: guid_text(high, low) for name, high, low in re.findall(
        r"PlumeEngineScript(\w+)VersionId\{\s*0x([0-9a-f]{16})ull,\s*0x([0-9a-f]{16})ull\}", text)}
    ids = {}
    for name, version_name, path in re.findall(
            r'\{PlumeEngineScript(\w+)Id,\s*PlumeEngineScript(\w+)VersionId,\s*"/Engine/Plume/([^"]+)"', text):
        if name != version_name or name not in assets or name not in versions:
            raise SystemExit(f"{IDS_HEADER.name}: row {path} has no matching id constants")
        ids[path] = (assets[name], versions[name])
    return ids


def version_properties(script):
    properties = {"version.major": 1}
    if script["minor"]:
        properties["version.minor"] = script["minor"]
    properties["libraryVisibility"] = script.get("visibility", "Library")
    if script.get("suggested"):
        properties["suggested"] = True
    for key in ("category", "keywords", "description"):
        if key in script:
            properties[key] = script[key]
    properties["moduleUsageMask"] = script["mask"]
    properties["numericOutputTypeSelection"] = "Largest"
    return properties


def import_package(commandlet, project, path, asset_id):
    source = ENGINE / "SourceArt" / "Plume" / (path + ".rplumescript")
    package = ENGINE / "Content" / "Plume" / (path + ".rasset")
    package.unlink(missing_ok=True)
    command = [str(commandlet), "asset-import", f"/Engine/Plume/{path}", str(source), f"--asset-id={asset_id}",
               f"--engine-dir={ENGINE}"]
    result = subprocess.run(command, cwd=project, capture_output=True, text=True)
    if result.returncode != 0:
        raise SystemExit(f"asset-import {path} failed ({result.returncode}):\n{result.stdout}{result.stderr}")


def main():
    args = sys.argv[1:]
    if not args:
        raise SystemExit(__doc__)
    content = Path(args.pop(0))
    dry = "--dry" in args
    if dry:
        args.remove("--dry")
    commandlet = None
    if "--import" in args:
        index = args.index("--import")
        commandlet = Path(args[index + 1])
        del args[index:index + 2]
    scripts = [script for script in SCRIPTS if not args or script["path"] in args]
    unknown = set(args) - {script["path"] for script in scripts}
    if unknown:
        raise SystemExit(f"not in SCRIPTS: {sorted(unknown)}")

    ids = load_ids()
    missing = [script["path"] for script in scripts if script["path"] not in ids]
    if missing:
        lines = [f"  {path}: asset {uuid.uuid4()}, version {uuid.uuid4()}" for path in missing]
        raise SystemExit("no PlumeEngineScriptIds.h row for these scripts; add rows (fresh ids below):\n"
                         + "\n".join(lines))

    for script in scripts:
        path = script["path"]
        asset_id, version_id = ids[path]
        package = content / (path + ".uasset")
        try:
            text, node_count, edge_count = convert({
                "engine": ENGINE, "content": content, "ue_exports": read_exports(package), "source": script["source"],
                "path": path,
                "role": script.get("role", "Function"), "asset_id": asset_id, "version_id": version_id,
                "properties": version_properties(script),
                "header": [f"{path.rsplit('/', 1)[-1]}: {script.get('header', SHAPE_HEADER)} "
                           f"({script.get('doc', SHAPE_DOC)})."],
            })
        except ConvertError as error:
            raise SystemExit(f"{path}: {error}")
        print(f"{path}: {node_count} nodes, {edge_count} edges")
        if dry:
            continue
        target = ENGINE / "SourceArt" / "Plume" / (path + ".rplumescript")
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text(text, encoding="utf-8", newline="\n")

    if commandlet and not dry:
        with tempfile.TemporaryDirectory() as project:
            (Path(project) / "Plume.rocksproject").write_text(PROJECT_FILE, encoding="utf-8")
            for script in scripts:
                import_package(commandlet, project, script["path"], ids[script["path"]][0])
                print(f"imported /Engine/Plume/{script['path']}")


if __name__ == "__main__":
    main()
