"""Generates Plume engine script sources from the UE 5.8 Niagara graphs (Docs/Design/Plume 06.12.18 PU4f2e).

Usage: python -I generate_library.py <Niagara content dir> [--dry] [--import <RocksCommandlet.exe>]
       [--ue-luts <header>] [path ...]

<Niagara content dir> is the UE clone's Engine/Plugins/FX/Niagara/Content with its packages fetched (the clone
keeps them in gitdeps: run fetch_niagara_content.py first). Each script listed in SCRIPTS (or only the given
paths, e.g. Functions/RandomPointInBox) is read with uasset_reader, converted with ue2plume and written to
Engine/SourceArt/Plume/<path>.rplumescript. Callees are read from the sources already written, so the table
lists callees first. --dry converts and prints the node and edge counts without writing.

Asset and version ids come from Engine/Source/Runtime/Plume/Public/Plume/PlumeEngineScriptIds.h, never from a
local file: a script that has no table row stops the run and prints fresh ids to add to the header.

--import re-creates Engine/Content/Plume/<path>.rasset with the commandlet asset-import (06.12.13) in a
temporary project, with the fixed asset id.

--ue-luts writes the LUTs the UE editor stored in the curve data interfaces (ShaderLUT and the four LUT fields) to a
test data header (09.11.9 PU8e2 — Engine/Source/Developer/PlumeCook/Tests/PlumeCurveUeLuts.h). It always reads every
script in SCRIPTS (path arguments do not narrow it, so the header is never partial) and works with --dry. The header
is formatted with the clang-format named by ROCKS_CLANG_FORMAT (the build's formatter), which must be set.
"""

import os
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
UPDATE_MODULE_DOC = "Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.20-UpdateForceModules.ko.md PU4f3c"
UPDATE_MODULE_HEADER = "particle update module, converted from the UE graph"
SOLVE_MODULE_DOC = "Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.20-UpdateForceModules.ko.md PU4f3d"
APPEARANCE_MODULE_DOC = "Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.21-UpdateAppearanceModules.ko.md PU4f4a"
SUBUV_DOC = "Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.22-SubUvAnimation.ko.md PU4f4b"
EMITTER_SPAWN_DOC = "Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.23-EmitterSpawnModules.ko.md PU4f5b"
RANDOM_HEADER = "random number function, converted from the UE graph"
EMITTER_MODULE_HEADER = "emitter spawn module, converted from the UE graph"
HELPER_HEADER = "helper function, converted from the UE graph"
EMITTER_STATE_DOC = "Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.24-EmitterState.ko.md PU4f5c"
EMITTER_STATE_FUNCTION_HEADER = "emitter execution state function, converted from the UE graph"
EMITTER_STATE_HEADER = "emitter life cycle module, converted from the UE graph"
SYSTEM_STATE_DOC = "Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.25-SystemState.ko.md PU4f5d"
SYSTEM_STATE_FUNCTION_HEADER = "system execution state function, converted from the UE graph"
SYSTEM_STATE_HEADER = "system life cycle module, converted from the UE graph"
EXPORT_DOC = "Docs/Design/Plume/09-DataPorts/09.15-Pu8f4ExportPort.ko.md PU8f4"
EXPORT_HEADER = "particle data export module, converted from the UE graph"
# UE FNiagaraModuleDependency 기본 OnlyEvaluateInScriptUsage(Spawn·Update·Event·SimulationStage bit 1–4)다.
ALL_DEPENDENCY_USAGES = 30
# --ue-luts 헤더의 한 줄 값 수다(clang-format 100열 안 — 4칸 들여쓰기 + "0x%08X, " 12자 × 8). 줄 나눔은
# 쓴 뒤 clang-format이 확정한다.
UE_LUT_VALUES_PER_LINE = 8
PROJECT_FILE = '{\n  "fileVersion": 1,\n  "engineVersion": "0.1",\n  "plugins": []\n}\n'

# path: UE content path under /Niagara (= Rocks /Engine/Plume path). source: the script source export of the
# version the step copies. minor: version.minor. mask: moduleUsageMask. visibility: libraryVisibility (default
# Library). The rest are UE version metadata.
SCRIPTS = [
    # 갱신 해석기 함수(06.12.20 PU4f3b).
    {"path": "Functions/Drag/DragVelocity", "source": "NiagaraScriptSource_0", "minor": 0, "mask": 248,
     "visibility": "Unexposed", "doc": UPDATE_DOC, "header": UPDATE_HEADER},
    # 이미터 상태 함수(06.12.24 PU4f5c) — Emitter State가 부른다.
    {"path": "Functions/Emitter/EmitterChangeState", "source": "NiagaraScriptSource_0", "minor": 0, "mask": 771,
     "category": "Emitter",
     "description": "Changes the Execution State of an emitter and checks for invalid state changes.",
     "doc": EMITTER_STATE_DOC, "header": EMITTER_STATE_FUNCTION_HEADER},
    # 시스템 상태 함수(06.12.25 PU4f5d) — System State가 부른다(mask 3075는 UE 값 그대로).
    {"path": "Functions/System/SystemChangeState", "source": "NiagaraScriptSource_0", "minor": 0, "mask": 3075,
     "category": "System",
     "description": "Changes the Execution State of a system and checks for invalid state changes.",
     "doc": SYSTEM_STATE_DOC, "header": SYSTEM_STATE_FUNCTION_HEADER},
    # 이미터 생성 모듈의 난수 함수(06.12.23 PU4f5b) — Random Range Float가 Get Random Info를 부른다.
    {"path": "Functions/GetRandomInfo", "source": "NiagaraScriptSource_0", "minor": 0, "mask": 504,
     "category": "Math", "keywords": "Random",
     "description": "Calculates info needed by other RNG functions about seeds and determinism,",
     "doc": EMITTER_SPAWN_DOC, "header": RANDOM_HEADER},
    # SubUV Animation이 부르는 timer 함수(06.12.22 PU4f4b) — SubUV보다 먼저 만든다(부르는 쪽 인터페이스).
    {"path": "Functions/Helpers/SetBoolByTimer", "source": "NiagaraScriptSource_0", "minor": 0, "mask": 1,
     "category": "Helpers", "keywords": "Bool Timer",
     "description": "Returns a bool which says whether a timer is active or not. Takes a timer attribute (Particles.MyDelayTimer, for example) as input and expects that attribute to be written back to the parameter map for subsequent reads as the timer ticks down. The timer is triggered by a \"Timer Trigger\" Which sets the state of the timer upon the toggling of the bool.",
     "doc": SUBUV_DOC, "header": HELPER_HEADER},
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
    {"path": "Functions/RandomRangeFloat", "source": "NiagaraScriptSource_0", "minor": 0, "mask": 504,
     "visibility": "Hidden", "category": "Math", "keywords": "Random",
     "description": "Generates uniform random numbers in an interval for floating point types.\r\n\r\n"
                    "Returns values between the Min and Max values, including Min but not Max.\r\n\r\n"
                    "If \"Override Seed\" is checked, which allows a manual seed input, the user can "
                    "optionally check \"Fixed Override Seed\" which will remove all additional seeding of the "
                    "random number w/ Unique Particle ID or Engine.System.TickCount, allowing for a 100% stable "
                    "random number based on the integer into the \"Seed\" input.",
     "doc": EMITTER_SPAWN_DOC, "header": RANDOM_HEADER},
    {"path": "Functions/Rotation/RotateVector2D", "source": "NiagaraScriptSource_0", "minor": 0, "mask": 249},
    {"path": "Functions/SphericalToCartesianCoordinates", "source": "NiagaraScriptSource_0", "minor": 0, "mask": 1,
     "description": "Generates Cartesian Coordinates from a spherical coordinate using normalized 0-1 angles, or radians.\n\nBy default, uses \nX = Cos(a) * Cos(p)\nY = Sin(a) * Cos(p)\nZ = Sin(p)\n\nToggling \"Use Polar Coordinate Form\"\nX = Cos(a) * Sin(a)\nY = Sin(p) * Sin(a)\nZ = Cos(a)"},
    {"path": "Functions/V2/RemapRange", "source": "NiagaraScriptSource_0", "minor": 0, "mask": 7,
     "category": "Utility", "description": "Remaps an input value from the input range to the output range."},
    # 이미터 생성 모듈(06.12.23 PU4f5b): 노출 판 소스는 Spawn Burst Instantaneous 1.1 = _1, Spawn Rate 1.0 = _0이다.
    {"path": "Modules/Emitter/SpawnBurst_Instantaneous", "source": "NiagaraScriptSource_1", "minor": 1,
     "mask": 3074, "role": "Module", "suggested": True, "category": "Spawning",
     "description": "Spawns a burst of particles instantaneously.",
     "doc": EMITTER_SPAWN_DOC, "header": EMITTER_MODULE_HEADER},
    {"path": "Modules/Emitter/SpawnRate", "source": "NiagaraScriptSource_0", "minor": 0, "mask": 1536,
     "role": "Module", "suggested": True, "category": "Spawning",
     "description": "Spawns particles continuously at a particular rate.",
     "doc": EMITTER_SPAWN_DOC, "header": EMITTER_MODULE_HEADER},
    # 이미터 수명 주기 모듈(06.12.24 PU4f5c): 노출 판 1.0의 소스는 NiagaraScriptSource_0이다(설명 끝 빈칸은 UE 그대로).
    {"path": "Modules/Emitter/EmitterState", "source": "NiagaraScriptSource_0", "minor": 0, "mask": 1024,
     "role": "Module", "category": "Emitter", "description": "Manages the Life Cycle behavior ",
     "doc": EMITTER_STATE_DOC, "header": EMITTER_STATE_HEADER},
    # 시스템 수명 주기 모듈(06.12.25 PU4f5d): 버전은 1.0 하나다.
    {"path": "Modules/System/SystemState", "source": "NiagaraScriptSource_0", "minor": 0, "mask": 4096,
     "role": "Module", "category": "Lifetime",
     "description": "Manages the System.Age value as well as the System.ExecutionState as the child emitters "
                    "update their states.",
     "doc": SYSTEM_STATE_DOC, "header": SYSTEM_STATE_HEADER},
    # UE Modules/ 폴더의 함수(usage Function — 06.12.20 PU4f3b).
    {"path": "Modules/Solvers/ApplyRotationVector", "source": "NiagaraScriptSource_0", "minor": 0, "mask": 249,
     "category": "Rotation", "keywords": "Rotation update velocity rate",
     "description": "Converts a Rotational Velocity vector into a quat and multiplies it against the existing orientation quat. ",
     "doc": UPDATE_DOC, "header": UPDATE_HEADER},
    # 입자 갱신 해석기 모듈(06.12.20 PU4f3d): 노출 판 1.0의 소스는 NiagaraScriptSource_0이다.
    {"path": "Modules/Solvers/SolveForcesAndVelocity", "source": "NiagaraScriptSource_0", "minor": 0, "mask": 160,
     "role": "Module", "category": "Forces", "keywords": "Force Solve",
     "description": "Takes the values accumulated into Transient.PhysicsForce, multiplies by Engine.DeltaTime and "
                    "adds to the current Velocity. Outputs the updated Particles.Velocity and Particles.Position."
                    "\r\n\r\nIf the forces have been converted to Velocity (Write to Intrinsic Properties is "
                    "checked in the advanced tab which means the force was applied to velocity), then zero out "
                    "Transient.PhysicsForce and Transient.PhysicsDrag.",
     "doc": SOLVE_MODULE_DOC, "header": UPDATE_MODULE_HEADER},
    # 모듈(06.12.19 PU4f2f): 노출 1.1의 소스는 NiagaraScriptSource_0이다.
    {"path": "Modules/Spawn/Location/V2/ShapeLocation", "source": "NiagaraScriptSource_0", "minor": 1, "mask": 248,
     "role": "Module", "suggested": True, "category": "Location",
     "keywords": "Sphere Cylinder Ring Torus Knot Disc Disk Cone Plane Box",
     "description": "Spawn particles using number of different shape primitives",
     "doc": MODULE_DOC, "header": MODULE_HEADER},
    # 입자 갱신 모듈(06.12.20 PU4f3c): 노출 판 소스는 Drag 1.1 = _1, Particle State 1.2 = _2다.
    {"path": "Modules/Update/Forces/Drag", "source": "NiagaraScriptSource_1", "minor": 1, "mask": 160,
     "role": "Module", "category": "Forces", "keywords": "Forces drag slow dampen reduce",
     "description": "Applies Drag directly to particle velocity and/or rotational velocity, irrespective of Mass."
                    "\r\n\r\nAccumulates into Transient.PhysicsDrag and Transient.PhysicsRotationalDrag which are "
                    "applied in Solve Forces and Velocity and Solve Rotational Forces And Velocity, respectively.",
     "doc": UPDATE_MODULE_DOC, "header": UPDATE_MODULE_HEADER},
    {"path": "Modules/Update/Lifetime/ParticleState", "source": "NiagaraScriptSource_2", "minor": 2, "mask": 160,
     "role": "Module", "category": "Lifetime",
     "description": "Manages Particle Age/Lifetime.\r\n\r\nTakes the current Particles.Age attribute and updates it by "
                    "adding Engine.DeltaTime. \r\n\r\nIf \"Enable Particle Lifetime Looping\" is set and \"Kill "
                    "Particles When Lifetime Has Elapsed\" is unset then Particles.Age will wrap around to 0 after "
                    "exceeding Particles.Lifetime.  \r\n\r\nElse if \"Kill Particles When Lifetime Has Elapsed\" is "
                    "disabled the particle lives indefinitely.\r\n\r\nOtherwise the particle is killed when "
                    "Particles.Age exceeds Particles.Lifetime.\r\n\r\nA normalized version of Particles.Age is stored "
                    "in Particles.NormalizedAge, where a value 0.0 is the birth of the particle and 1.0 is a full "
                    "lifetime. This is convenient in animated ranges.",
     "doc": UPDATE_MODULE_DOC, "header": UPDATE_MODULE_HEADER},
    # 입자 갱신 외형 모듈(06.12.21 PU4f4a): 노출 판 소스는 Scale Color 1.1 = _1, Scale Sprite Size 1.1 = _1,
    # Sprite Rotation Rate 1.0 = _0이다. 커브 모드는 포트 호출이라 PU8 전 막힌다(PUO15).
    {"path": "Modules/Update/Color/ScaleColor", "source": "NiagaraScriptSource_1", "minor": 1, "mask": 224,
     "role": "Module", "suggested": True, "category": "Color",
     "description": "By Default, accepts the initial color as determined in the particle spawn script (Cached off as "
                    "Particles.Initial.Color), and scales the RGB and Alpha components separately.",
     "doc": APPEARANCE_MODULE_DOC, "header": UPDATE_MODULE_HEADER},
    {"path": "Modules/Update/Size/ScaleSpriteSize", "source": "NiagaraScriptSource_1", "minor": 1, "mask": 160,
     "role": "Module", "category": "Size",
     "description": "Takes the initial particle scale as set in the spawn script, and scales it by a scale factor.",
     "doc": APPEARANCE_MODULE_DOC, "header": UPDATE_MODULE_HEADER},
    {"path": "Modules/Update/Orientation/SpriteRotationRate", "source": "NiagaraScriptSource_0", "minor": 0,
     "mask": 224, "role": "Module", "category": "Orientation",
     "keywords": "Rotation Mesh Orient Orientation Turn Rotate",
     "description": "Rotate a sprite over time. Input is in Degrees, use the NormalizedAngleToDegrees dynamic input to "
                    "remap the input range to 0-1 if desired.",
     "doc": APPEARANCE_MODULE_DOC, "header": UPDATE_MODULE_HEADER},
    {"path": "Modules/Update/SubUV/V2/SubUVAnimation", "source": "NiagaraScriptSource_2", "minor": 2,
     "mask": 1786, "role": "Module", "category": "SubUV", "keywords": "Flipbook UV Movie Loop",
     "doc": SUBUV_DOC, "header": UPDATE_MODULE_HEADER},
    # Export 포트 모듈(09.15.7 PU8f4) — Set Bool By Timer를 부른다(표에서 앞에 놓였다).
    {"path": "Modules/ExportParticleData/ExportParticleDataToBlueprint", "source": "NiagaraScriptSource_0",
     "minor": 0, "mask": 250, "role": "Module", "category": "Export", "keywords": "Gameplay Code BP Blueprint",
     "doc": EXPORT_DOC, "header": EXPORT_HEADER},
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


def ue_version_data(exports, source):
    """The UE VersionedNiagaraScriptData whose graph source is `source` (the converted version)."""
    for export in exports:
        if export.get("class") != "NiagaraScript":
            continue
        for item in export["props"].get("VersionData") or []:
            if (item.get("Source") or {}).get("ref", "").endswith("." + source):
                return item
    raise SystemExit(f"no UE version data for source {source}")


def enum_entry(value):
    """UE enum text "EType::Entry" → "Entry"."""
    return value.rsplit("::", 1)[-1]


def version_properties(script, ue_version):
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
    # 변경 설명·제공 의존·필요 의존은 UE 버전 데이터 그대로다(06.12.20 PU4f3c — PUD106 꼴, 배열은 쉼표 목록).
    change = (ue_version.get("VersionChangeDescription") or {}).get("text", "")
    if change:
        properties["changeNote"] = change
    provided = ue_version.get("ProvidedDependencies") or []
    if any("," in name for name in provided):
        raise SystemExit(f"{script['path']}: provided dependency name with a comma: {provided}")
    if provided:
        properties["providedDependencies"] = ",".join(provided)
    for index, dependency in enumerate(ue_version.get("RequiredDependencies") or []):
        key = f"moduleDependencies[{index}]"
        properties[key] = "{}"
        properties[key + ".id"] = dependency["Id"]
        properties[key + ".type"] = enum_entry(dependency["Type"])
        properties[key + ".scriptConstraint"] = enum_entry(dependency["ScriptConstraint"])
        if dependency.get("RequiredVersion"):
            properties[key + ".requiredVersion"] = dependency["RequiredVersion"]
        # UE OnlyEvaluateInScriptUsage는 ENiagaraModuleDependencyUsage 값 bit다(Rocks 같은 번호). 기본은 네 단계 전부.
        usage = int(dependency.get("OnlyEvaluateInScriptUsage", ALL_DEPENDENCY_USAGES))
        if usage != ALL_DEPENDENCY_USAGES:
            properties[key + ".evaluateUsageMask"] = usage
        description = (dependency.get("Description") or {}).get("text", "")
        if description:
            properties[key + ".description"] = description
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


def convert_script(content, script, ids, ue_luts=None, warnings=None):
    path = script["path"]
    asset_id, version_id = ids[path]
    exports = read_exports(content / (path + ".uasset"))
    try:
        return convert({
            "engine": ENGINE, "content": content, "ue_exports": exports, "source": script["source"],
            "path": path,
            "role": script.get("role", "Function"), "asset_id": asset_id, "version_id": version_id,
            "properties": version_properties(script, ue_version_data(exports, script["source"])),
            "header": [f"{path.rsplit('/', 1)[-1]}: {script.get('header', SHAPE_HEADER)} "
                       f"({script.get('doc', SHAPE_DOC)})."],
            "ue_luts": ue_luts, "warnings": warnings,
        })
    except ConvertError as error:
        raise SystemExit(f"{path}: {error}")


def ue_luts_header(records):
    """UE 저장 LUT 기록(09.11.9)을 시험 데이터 헤더 글로 만든다. 값은 float bit hex다."""
    lines = [
        "// Generated by Tools/PlumeUeGraphImport/generate_library.py --ue-luts (Docs/Design/Plume/",
        "// 09-DataPorts/09.11-Pu8eCurvePorts.ko.md 9.11.9). Do not edit: run",
        "//   python -I Tools/PlumeUeGraphImport/generate_library.py <Niagara content dir> --dry \\",
        "//       --ue-luts Engine/Source/Developer/PlumeCook/Tests/PlumeCurveUeLuts.h",
        "#pragma once",
        "",
        '#include "PlumeCurveUeLut.h"',
        "",
        "#include <Base/Types.h>",
        "",
        "namespace rocks::plume_cook_test {",
        "",
    ]
    for index, record in enumerate(records):
        values = record["lut"]["values"]
        lines.append(f"inline constexpr uint32 CurveUeLut{index}Values[] = {{")
        for start in range(0, len(values), UE_LUT_VALUES_PER_LINE):
            chunk = values[start:start + UE_LUT_VALUES_PER_LINE]
            lines.append("    " + " ".join(f"0x{value:08X}," for value in chunk))
        lines.append("};")
        lines.append("")
    lines.append("inline constexpr PlumeCurveUeLut CurveUeLuts[] = {")
    for index, record in enumerate(records):
        lut = record["lut"]
        lines += [
            "    {",
            f'        .script = "{record["script"]}",',
            f'        .node = "{record["node"]}",',
            f'        .input = "{record["input"]}",',
            f'        .portClass = "{record["class"]}",',
            f"        .minTime = 0x{lut['LUTMinTime']:08X},",
            f"        .maxTime = 0x{lut['LUTMaxTime']:08X},",
            f"        .invTimeRange = 0x{lut['LUTInvTimeRange']:08X},",
            f"        .samplesMinusOne = 0x{lut['LUTNumSamplesMinusOne']:08X},",
            f"        .values = CurveUeLut{index}Values,",
            f"        .valueCount = {len(lut['values'])},",
            "    },",
        ]
    lines += ["};", "", "} // namespace rocks::plume_cook_test", ""]
    return "\n".join(lines)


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
    ue_luts_path = None
    if "--ue-luts" in args:
        index = args.index("--ue-luts")
        ue_luts_path = Path(args[index + 1])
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

    warnings = []
    for script in scripts:
        path = script["path"]
        text, node_count, edge_count = convert_script(content, script, ids, warnings=warnings)
        print(f"{path}: {node_count} nodes, {edge_count} edges")
        if dry:
            continue
        target = ENGINE / "SourceArt" / "Plume" / (path + ".rplumescript")
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text(text, encoding="utf-8", newline="\n")

    for warning in warnings:
        print(f"warning: {warning}")

    if ue_luts_path is not None:
        # 경로 인자와 무관하게 SCRIPTS 전체에서 만든다(일부만 쓴 헤더가 생기지 않게 — 09.11.9).
        records = []
        missing = [script["path"] for script in SCRIPTS if script["path"] not in ids]
        if missing:
            raise SystemExit(f"no PlumeEngineScriptIds.h row for {missing}")
        for script in SCRIPTS:
            convert_script(content, script, ids, ue_luts=records)
        formatter = os.environ.get("ROCKS_CLANG_FORMAT")
        if not formatter:
            raise SystemExit("--ue-luts needs ROCKS_CLANG_FORMAT (the clang-format the build uses)")
        ue_luts_path.write_text(ue_luts_header(records), encoding="utf-8", newline="\n")
        subprocess.run([formatter, f"--style=file:{ROOT / '.clang-format'}", "-i", str(ue_luts_path)], check=True)
        print(f"wrote {len(records)} UE LUTs to {ue_luts_path}")

    if commandlet and not dry:
        with tempfile.TemporaryDirectory() as project:
            (Path(project) / "Plume.rocksproject").write_text(PROJECT_FILE, encoding="utf-8")
            for script in scripts:
                import_package(commandlet, project, script["path"], ids[script["path"]][0])
                print(f"imported /Engine/Plume/{script['path']}")


if __name__ == "__main__":
    main()
