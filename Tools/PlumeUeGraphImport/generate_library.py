"""Generates Plume engine script sources from the UE 5.8 Niagara graphs (Docs/Design/Plume 06.12.18 PU4f2e).

Usage: python -I generate_library.py <Niagara content dir> [--dry] [--import <RocksCommandlet.exe> [--import-all]]
       [--ue-luts <header>] [path ...]

<Niagara content dir> is the UE clone's Engine/Plugins/FX/Niagara/Content with its packages fetched (the clone
keeps them in gitdeps: run fetch_niagara_content.py first). Each script listed in SCRIPTS (or only the given
paths, e.g. Functions/RandomPointInBox) is read with uasset_reader, converted with ue2plume and written to
Engine/SourceArt/Plume/<path>.rplumescript. Callees are read from the sources already written, so the table
lists callees first. --dry converts and prints the node and edge counts without writing.

Asset and version ids come from Engine/Source/Runtime/Plume/Public/Plume/PlumeEngineScriptIds.h, never from a
local file: a script that has no table row stops the run and prints fresh ids to add to the header.

--import re-creates Engine/Content/Plume/<path>.rasset with the commandlet asset-import (06.12.13) in a
temporary project, with the fixed asset id. --import-all (with --import) re-imports every row of the id table, the
hand-written sources too (after the PlumeScript type version rises — 09.21.14 PU8g4f).

SCRIPTS holds only the path, the Rocks name and the first-line header. The graph source, version, role and metadata
come from the UE package through a closed key list (09.21.14 PUD394·PUD395): an unknown key, or a value Plume does
not move, stops the run.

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
from ue2plume import NIAGARA_CUSTOM_VERSION_GUID, ConvertError, convert  # noqa: E402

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
MESH_DOC = "Docs/Design/Plume/09-DataPorts/09.21.14-Pu8g4fEngineSourceLibrary.ko.md PU8g4f"
MESH_FUNCTION_HEADER = "mesh sampling function, converted from the UE graph"
MESH_MODULE_HEADER = "mesh sampling module, converted from the UE graph"
MESH_DYNAMIC_INPUT_HEADER = "mesh sampling dynamic input, converted from the UE graph"
CAMERA_DOC = "Docs/Design/Plume/09-DataPorts/09.23-Pu8hExternalPortAndIssues.ko.md PU8h3"
CAMERA_MODULE_HEADER = "camera distance module, converted from the UE graph"
CAMERA_FUNCTION_HEADER = "camera property function, converted from the UE graph"
CAMERA_DYNAMIC_INPUT_HEADER = "camera distance dynamic input, converted from the UE graph"
# UE FNiagaraModuleDependency 기본 OnlyEvaluateInScriptUsage(Spawn·Update·Event·SimulationStage bit 1–4)다.
ALL_DEPENDENCY_USAGES = 30
# --ue-luts 헤더의 한 줄 값 수다(clang-format 100열 안 — 4칸 들여쓰기 + "0x%08X, " 12자 × 8). 줄 나눔은
# 쓴 뒤 clang-format이 확정한다.
UE_LUT_VALUES_PER_LINE = 8
PROJECT_FILE = '{\n  "fileVersion": 1,\n  "engineVersion": "0.1",\n  "plugins": []\n}\n'

# path: UE content path under /Niagara (= Rocks /Engine/Plume path). name: the Rocks id constant name
# (PlumeEngineScript<name>Id — 09.21.14 PUD396). doc·header: the source's first line. Everything else (graph source,
# version, role, visibility, texts, dependencies, deprecation, notes) is read from the UE package (PUD394·PUD395).
SCRIPTS = [
    # 갱신 해석기 함수(06.12.20 PU4f3b).
    {"path": "Functions/Drag/DragVelocity", "name": "DragVelocity", "doc": UPDATE_DOC, "header": UPDATE_HEADER},
    # 이미터 상태 함수(06.12.24 PU4f5c) — Emitter State가 부른다.
    {"path": "Functions/Emitter/EmitterChangeState", "name": "EmitterChangeState", "doc": EMITTER_STATE_DOC,
     "header": EMITTER_STATE_FUNCTION_HEADER},
    # 시스템 상태 함수(06.12.25 PU4f5d) — System State가 부른다(mask 3075는 UE 값 그대로).
    {"path": "Functions/System/SystemChangeState", "name": "SystemChangeState", "doc": SYSTEM_STATE_DOC,
     "header": SYSTEM_STATE_FUNCTION_HEADER},
    # 이미터 생성 모듈의 난수 함수(06.12.23 PU4f5b) — Random Range Float가 Get Random Info를 부른다.
    {"path": "Functions/GetRandomInfo", "name": "GetRandomInfo", "doc": EMITTER_SPAWN_DOC, "header": RANDOM_HEADER},
    # SubUV Animation이 부르는 timer 함수(06.12.22 PU4f4b) — SubUV보다 먼저 만든다(부르는 쪽 인터페이스).
    {"path": "Functions/Helpers/SetBoolByTimer", "name": "SetBoolByTimer", "doc": SUBUV_DOC, "header": HELPER_HEADER},
    {"path": "Functions/Math/CentimeterMeterConversion", "name": "CentimeterMeterConversion", "doc": UPDATE_DOC,
     "header": MATH_HEADER},
    {"path": "Functions/IsolateLongestVectorComponent", "name": "IsolateLongestVectorComponent"},
    {"path": "Functions/NormalizedExecutionIndex", "name": "NormalizedExecutionIndex"},
    {"path": "Functions/ParametricTorus", "name": "ParametricTorus"},
    {"path": "Functions/ParametricTorusKnot", "name": "ParametricTorusKnot"},
    {"path": "Functions/PolarToCartesianCoordinates", "name": "PolarToCartesianCoordinates"},
    {"path": "Functions/RandomPointInBox", "name": "RandomPointInBox"},
    {"path": "Functions/RandomRangeFloat", "name": "RandomRangeFloat", "doc": EMITTER_SPAWN_DOC,
     "header": RANDOM_HEADER},
    {"path": "Functions/Rotation/RotateVector2D", "name": "RotateVector2D"},
    {"path": "Functions/SphericalToCartesianCoordinates", "name": "SphericalToCartesianCoordinates"},
    {"path": "Functions/V2/RemapRange", "name": "RemapRange"},
    # 이미터 생성 모듈(06.12.23 PU4f5b).
    {"path": "Modules/Emitter/SpawnBurst_Instantaneous", "name": "SpawnBurst_Instantaneous",
     "doc": EMITTER_SPAWN_DOC, "header": EMITTER_MODULE_HEADER},
    {"path": "Modules/Emitter/SpawnRate", "name": "SpawnRate", "doc": EMITTER_SPAWN_DOC,
     "header": EMITTER_MODULE_HEADER},
    # 이미터 수명 주기 모듈(06.12.24 PU4f5c — 설명 끝 빈칸은 UE 그대로).
    {"path": "Modules/Emitter/EmitterState", "name": "EmitterState", "doc": EMITTER_STATE_DOC,
     "header": EMITTER_STATE_HEADER},
    # 시스템 수명 주기 모듈(06.12.25 PU4f5d).
    {"path": "Modules/System/SystemState", "name": "SystemState", "doc": SYSTEM_STATE_DOC,
     "header": SYSTEM_STATE_HEADER},
    # UE Modules/ 폴더의 함수(usage Function — 06.12.20 PU4f3b).
    {"path": "Modules/Solvers/ApplyRotationVector", "name": "ApplyRotationVector", "doc": UPDATE_DOC,
     "header": UPDATE_HEADER},
    # 입자 갱신 해석기 모듈(06.12.20 PU4f3d).
    {"path": "Modules/Solvers/SolveForcesAndVelocity", "name": "SolveForcesAndVelocity", "doc": SOLVE_MODULE_DOC,
     "header": UPDATE_MODULE_HEADER},
    # 모듈(06.12.19 PU4f2f).
    {"path": "Modules/Spawn/Location/V2/ShapeLocation", "name": "ShapeLocation", "doc": MODULE_DOC,
     "header": MODULE_HEADER},
    # 입자 갱신 모듈(06.12.20 PU4f3c).
    {"path": "Modules/Update/Forces/Drag", "name": "Drag", "doc": UPDATE_MODULE_DOC, "header": UPDATE_MODULE_HEADER},
    {"path": "Modules/Update/Lifetime/ParticleState", "name": "ParticleState", "doc": UPDATE_MODULE_DOC,
     "header": UPDATE_MODULE_HEADER},
    # 입자 갱신 외형 모듈(06.12.21 PU4f4a). 커브 모드는 포트 호출이라 PU8 전 막힌다(PUO15).
    {"path": "Modules/Update/Color/ScaleColor", "name": "ScaleColor", "doc": APPEARANCE_MODULE_DOC,
     "header": UPDATE_MODULE_HEADER},
    {"path": "Modules/Update/Size/ScaleSpriteSize", "name": "ScaleSpriteSize", "doc": APPEARANCE_MODULE_DOC,
     "header": UPDATE_MODULE_HEADER},
    {"path": "Modules/Update/Orientation/SpriteRotationRate", "name": "SpriteRotationRate",
     "doc": APPEARANCE_MODULE_DOC, "header": UPDATE_MODULE_HEADER},
    {"path": "Modules/Update/SubUV/V2/SubUVAnimation", "name": "SubUVAnimation", "doc": SUBUV_DOC,
     "header": UPDATE_MODULE_HEADER},
    # Export 포트 모듈(09.15.7 PU8f4) — Set Bool By Timer를 부른다(표에서 앞에 놓였다).
    {"path": "Modules/ExportParticleData/ExportParticleDataToBlueprint", "name": "ExportParticleDataToBlueprint",
     "doc": EXPORT_DOC, "header": EXPORT_HEADER},
    # 메시 원본과 그 호출 대상(09.21.14 PU8g4f) — 호출 대상이 먼저다. 1–13은 새 호출 대상 함수다.
    {"path": "Functions/Math/NearlyEqual", "name": "NearlyEqual", "doc": MESH_DOC, "header": MESH_FUNCTION_HEADER},
    {"path": "Functions/Helpers/PointPlaneDistance", "name": "PointPlaneDistance", "doc": MESH_DOC,
     "header": MESH_FUNCTION_HEADER},
    {"path": "Functions/Math/CalculateLinePlaneIntersection", "name": "CalculateLinePlaneIntersection",
     "doc": MESH_DOC, "header": MESH_FUNCTION_HEADER},
    {"path": "Functions/Math/BarycentricCoordinates/TranslateBarycentricEdgeCoordinates",
     "name": "TranslateBarycentricEdgeCoordinates", "doc": MESH_DOC, "header": MESH_FUNCTION_HEADER},
    {"path": "Functions/Math/BarycentricCoordinates/ValidateBarycentricCoordinates",
     "name": "ValidateBarycentricCoordinates", "doc": MESH_DOC, "header": MESH_FUNCTION_HEADER},
    {"path": "Functions/SimulationStageIterationInfo", "name": "SimulationStageIterationInfo", "doc": MESH_DOC,
     "header": MESH_FUNCTION_HEADER},
    {"path": "Functions/Rotation/QuaternionToRotationMatrix", "name": "QuaternionToRotationMatrix",
     "doc": MESH_DOC, "header": MESH_FUNCTION_HEADER},
    {"path": "Functions/Localspace/TransformQuaternion", "name": "TransformQuaternion", "doc": MESH_DOC,
     "header": MESH_FUNCTION_HEADER},
    {"path": "Functions/CalculateTriangleArea", "name": "CalculateTriangleArea", "doc": MESH_DOC,
     "header": MESH_FUNCTION_HEADER},
    {"path": "Functions/RandomRangeInteger", "name": "RandomRangeInteger", "doc": MESH_DOC,
     "header": MESH_FUNCTION_HEADER},
    {"path": "Functions/V2/FindPlaneNormal", "name": "FindPlaneNormal", "doc": MESH_DOC,
     "header": MESH_FUNCTION_HEADER},
    {"path": "Functions/Math/BarycentricCoordinates/FindBarycentricCoordinate", "name": "FindBarycentricCoordinate",
     "doc": MESH_DOC, "header": MESH_FUNCTION_HEADER},
    {"path": "Functions/Helpers/ProjectPositionOnPlane", "name": "ProjectPositionOnPlane", "doc": MESH_DOC,
     "header": MESH_FUNCTION_HEADER},
    # 14·15: SkeletalMesh 원본 함수(15는 FindPlaneNormal 1.0을 부른다 — 규칙 1·2).
    {"path": "Functions/Math/DeriveTriangleInformation", "name": "DeriveTriangleInformation", "doc": MESH_DOC,
     "header": MESH_FUNCTION_HEADER},
    {"path": "Functions/SkeletalMesh/FindSkeletalMeshTriangleNormal", "name": "FindSkeletalMeshTriangleNormal",
     "doc": MESH_DOC, "header": MESH_FUNCTION_HEADER},
    # 16–20: StaticMesh 원본(9.20.10절).
    {"path": "Modules/Spawn/MeshInterface/SampleStaticMesh", "name": "SampleStaticMesh", "doc": MESH_DOC,
     "header": MESH_MODULE_HEADER},
    {"path": "Modules/Spawn/MeshInterface/SampleStaticMesh_PositionOnly", "name": "SampleStaticMesh_PositionOnly",
     "doc": MESH_DOC, "header": MESH_MODULE_HEADER},
    {"path": "DynamicInputs/DataInterface/RandomTriCoordinate_StaticMesh", "name": "RandomTriCoordinate_StaticMesh",
     "doc": MESH_DOC, "header": MESH_DYNAMIC_INPUT_HEADER},
    {"path": "Modules/Spawn/Location/StaticMeshLocation", "name": "StaticMeshLocation", "doc": MESH_DOC,
     "header": MESH_MODULE_HEADER},
    {"path": "Modules/Spawn/Velocity/StaticMeshVelocity", "name": "StaticMeshVelocity", "doc": MESH_DOC,
     "header": MESH_MODULE_HEADER},
    # 21–26: SkeletalMesh 동적 입력(9.21.9절).
    {"path": "DynamicInputs/DataInterface/RandomTriCoordinate_SkeletalMesh",
     "name": "RandomTriCoordinate_SkeletalMesh", "doc": MESH_DOC, "header": MESH_DYNAMIC_INPUT_HEADER},
    {"path": "DynamicInputs/Meshes/GetVertexCount", "name": "GetVertexCount", "doc": MESH_DOC,
     "header": MESH_DYNAMIC_INPUT_HEADER},
    {"path": "DynamicInputs/Meshes/RandomSpecificBone", "name": "RandomSpecificBone", "doc": MESH_DOC,
     "header": MESH_DYNAMIC_INPUT_HEADER},
    {"path": "DynamicInputs/Meshes/RandomSpecificSocket", "name": "RandomSpecificSocket", "doc": MESH_DOC,
     "header": MESH_DYNAMIC_INPUT_HEADER},
    {"path": "DynamicInputs/Meshes/SpecificBone", "name": "SpecificBone", "doc": MESH_DOC,
     "header": MESH_DYNAMIC_INPUT_HEADER},
    {"path": "DynamicInputs/Meshes/SpecificSocket", "name": "SpecificSocket", "doc": MESH_DOC,
     "header": MESH_DYNAMIC_INPUT_HEADER},
    # 27–29: TraverseSkeletalMesh의 필요 의존을 제공하는 짝 모듈.
    {"path": "Modules/Mesh/InitializeTraverseSkeletalMesh", "name": "InitializeTraverseSkeletalMesh",
     "doc": MESH_DOC, "header": MESH_MODULE_HEADER},
    {"path": "Modules/Mesh/PrepareTraverseSkeletalMesh", "name": "PrepareTraverseSkeletalMesh", "doc": MESH_DOC,
     "header": MESH_MODULE_HEADER},
    {"path": "Modules/Mesh/ApplyTraverseSkeletalMeshUpdate", "name": "ApplyTraverseSkeletalMeshUpdate",
     "doc": MESH_DOC, "header": MESH_MODULE_HEADER},
    # 30–37: 나머지 SkeletalMesh 모듈(34는 폐기 — 35와 이름이 겹쳐 접미를 붙인다, PUD396).
    {"path": "Modules/Mesh/TraverseSkeletalMesh", "name": "TraverseSkeletalMesh", "doc": MESH_DOC,
     "header": MESH_MODULE_HEADER},
    {"path": "Modules/Spawn/Location/V2/SkeletalMeshLocation", "name": "SkeletalMeshLocation", "doc": MESH_DOC,
     "header": MESH_MODULE_HEADER},
    {"path": "Modules/Spawn/MeshInterface/Initialize_MeshReproductionSprite",
     "name": "Initialize_MeshReproductionSprite", "doc": MESH_DOC, "header": MESH_MODULE_HEADER},
    {"path": "Modules/Spawn/MeshInterface/SampleSkeletalMeshSkeleton", "name": "SampleSkeletalMeshSkeleton",
     "doc": MESH_DOC, "header": MESH_MODULE_HEADER},
    {"path": "Modules/Spawn/MeshInterface/SampleSkeletalMeshSurface", "name": "SampleSkeletalMeshSurfaceDeprecated",
     "doc": MESH_DOC, "header": MESH_MODULE_HEADER},
    {"path": "Modules/Spawn/MeshInterface/Surface/SampleSkeletalMeshSurface", "name": "SampleSkeletalMeshSurface",
     "doc": MESH_DOC, "header": MESH_MODULE_HEADER},
    {"path": "Modules/Update/MeshInterface/SampleSkeletalMesh", "name": "SampleSkeletalMesh", "doc": MESH_DOC,
     "header": MESH_MODULE_HEADER},
    {"path": "Modules/Update/MeshInterface/Update_MeshReproductionSprite", "name": "Update_MeshReproductionSprite",
     "doc": MESH_DOC, "header": MESH_MODULE_HEADER},
    # 38–40: 카메라 거리 규모 자리(9.4절 등급 A — 9.23.5절 PU8h3, PUD417): GPU 길 피호출 함수, 라이브러리에 보이는
    # 동적 입력 DistanceToCamera, UE가 감춘 모듈 ScaleAttributesByCameraDistance.
    {"path": "Functions/Camera/GetCameraPropertiesGPU", "name": "GetCameraPropertiesGPU", "doc": CAMERA_DOC,
     "header": CAMERA_FUNCTION_HEADER},
    {"path": "DynamicInputs/Camera/DistanceToCamera", "name": "DistanceToCamera", "doc": CAMERA_DOC,
     "header": CAMERA_DYNAMIC_INPUT_HEADER},
    {"path": "Modules/Update/Camera/ScaleAttributesByCameraDistance", "name": "ScaleAttributesByCameraDistance",
     "doc": CAMERA_DOC, "header": CAMERA_MODULE_HEADER},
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


def ue_script_props(exports, path):
    """The NiagaraScript export's properties."""
    scripts = [export for export in exports if export.get("class") == "NiagaraScript"]
    if len(scripts) != 1:
        raise SystemExit(f"{path}: {len(scripts)} NiagaraScript exports")
    return scripts[0]["props"]


def ue_converted_version(script_props, path):
    """The version data the library copies (UE GetScriptData — 09.21.14 PUD386): the exposed version, or
    VersionData[0] when versioning is off (ExposedVersion may then be missing from VersionData)."""
    versions = script_props.get("VersionData") or []
    if not versions:
        raise SystemExit(f"{path}: no UE version data")
    if not script_props.get("bVersioningEnabled"):
        return versions[0]
    exposed = [data for data in versions if data["Version"]["VersionGuid"] == script_props.get("ExposedVersion")]
    if len(exposed) != 1:
        raise SystemExit(f"{path}: the exposed version is not in the version data")
    return exposed[0]


def enum_entry(value):
    """UE enum text "EType::Entry" → "Entry"."""
    return value.rsplit("::", 1)[-1]


def is_default(value):
    """Reader value equal to an empty UE default: false, zero, empty text/string/array/map, null reference."""
    if value in (None, False, 0, "", [], {}):
        return True
    if isinstance(value, dict):
        if "text" in value:
            return not value["text"]
        return all(is_default(item) for key, item in value.items() if key != "_struct")
    if isinstance(value, list):
        return all(is_default(item) for item in value)
    return False


def text_of(value):
    # UE FText 원문의 CRLF 줄끝은 LF로 맞춘다(변환기 Custom HLSL과 같은 규칙 — 원본 글은 LF, PUD406).
    return (value or {}).get("text", "").replace("\r\n", "\n")


# UE 판 데이터 키의 닫힌 목록(09.21.14 PUD395). MOVED는 version_properties가 옮기고, IGNORED는 값이 아니다.
# DEFAULT_ONLY는 기본값이 아니면 오류다(값은 UE 생성자 기본 — 없으면 빈 값). DEFERRED는 알려진 값만 받는다.
VERSION_MOVED = {"Version", "Source", "Category", "Keywords", "Description", "LibraryVisibility", "bSuggested",
                 "ModuleUsageBitmask", "ProvidedDependencies", "RequiredDependencies", "VersionChangeDescription",
                 "NumericOutputTypeSelectionMode", "bDeprecated", "DeprecationRecommendation", "DeprecationMessage",
                 "bExperimental", "ExperimentalMessage", "NoteMessage"}
VERSION_IGNORED = {"LastGeneratedVMId", "_struct"}
VERSION_DEFAULT_ONLY = {
    "CollapsedViewFormat": None, "InlineExpressionFormat": None,
    "InlineGraphFormat": None, "Highlights": None, "InlineOverviewDisplayName": None,
    "DebugDrawMessage": None, "AssetTagDefinitionReferences": None,
    "bCanBeUsedForTypeConversions": None, "bUsePythonScriptConversion": None, "PythonConversionScript": None,
    "ConversionScriptAsset": None, "PythonUpdateScript": None, "ScriptAsset": None, "UpdateUtilityClass": None,
    "ConversionScriptExecution": "ENiagaraPythonUpdateScriptReference::ScriptAsset",
    "UpdateScriptExecution": "ENiagaraPythonUpdateScriptReference::None"}
VERSION_DEFERRED = {"ParameterDefinitionsSubscriptions", "ScriptMetaData", "ConversionUtility", "InputSections"}
# 스크립트 입력 구역(UE InputSections_DEPRECATED — UE는 그래프 매개변수 계층으로 옮긴다, NiagaraGraph.cpp
# MigrateParameterScriptDataToHierarchyRoot)의 받는 항목 칸이다(PUO48).
INPUT_SECTION_KEYS = {"SectionIdentifier", "SectionDisplayName", "Tooltip", "Categories", "bEnabled", "_struct"}
# 타임라인 메타(06.12.24절 — PU20 타임라인이 옮김)의 받는 키와 값이다.
TIMELINE_METADATA = {"NiagaraTimelineSectionClass": {"MovieSceneNiagaraEmitterSection"},
                     "TimelineMode": {"Key", "TimeRange"}}
# 버전 변환 도구(06.12.24절 — PU21 버전 변환 hook이 다룸)의 받는 class다.
CONVERSION_UTILITIES = {"/Script/NiagaraEditor.NiagaraConvertInPlaceEmitterAndSystemState"}
VERSION_STRUCT_KEYS = {"MajorVersion", "MinorVersion", "VersionGuid", "bIsVisibleInVersionSelector", "_struct"}
SCRIPT_MOVED = {"Usage", "bVersioningEnabled", "ExposedVersion", "VersionData"}
SCRIPT_IGNORED = {"CachedScriptVM", "CachedScriptVMId", "CachedDefaultDataInterfaces", "RapidIterationParameters"}
SCRIPT_DEFERRED = {"ValidationRules"}
# 미룸 키의 받는 값(PUO47): 매개변수 정의 구독은 엔진 정의 자산, 검증 규칙은 칸 없는 NoFixedDeltaTime.
ENGINE_PARAMETER_DEFINITIONS = "/Niagara/ParameterDefinitions/"
NO_FIXED_DELTA_TIME_RULE = "NiagaraValidationRule_NoFixedDeltaTime"
ROLES = {"ENiagaraScriptUsage::Function": "Function", "ENiagaraScriptUsage::Module": "Module",
         "ENiagaraScriptUsage::DynamicInput": "DynamicInput"}
NUMERIC_OUTPUT_MODES = {"None", "Largest", "Smallest", "Scalar", "Custom"}


def check_metadata(path, exports, script_props, data, notices):
    """Rejects UE metadata the library would drop (PUD395); records notices for the deferred keys."""
    for key, value in script_props.items():
        if key in SCRIPT_MOVED or key in SCRIPT_IGNORED:
            continue
        if key not in SCRIPT_DEFERRED:
            raise SystemExit(f"{path}: unknown UE script field {key}")
        by_path = {f"{export.get('outer', '').split('.')[0]}.{export['name']}": export for export in exports}
        for rule in value or []:
            export = by_path.get(rule.get("ref", ""))
            if export is None or export.get("class") != NO_FIXED_DELTA_TIME_RULE or not is_default(
                    {key: item for key, item in export.get("props", {}).items() if key != "_struct"}):
                raise SystemExit(f"{path}: UE validation rule {rule} is not supported (Plume PUO47)")
        if value:
            notices.append(f"{path}: the Unreal validation rule NoFixedDeltaTime is not moved yet (Plume PUO47)")
    for key, value in data.items():
        if key in VERSION_MOVED or key in VERSION_IGNORED:
            continue
        if key == "ScriptMetaData":
            for entry in value or []:
                if len(entry) != 2 or entry[1] not in TIMELINE_METADATA.get(entry[0], ()):
                    raise SystemExit(f"{path}: UE script metadata {entry} is not supported")
            if value:
                notices.append(f"{path}: the Unreal timeline metadata is not moved yet (Plume PU20 — 06.12.24)")
            continue
        if key == "InputSections":
            for section in value or []:
                if not isinstance(section, dict) or set(section) - INPUT_SECTION_KEYS:
                    raise SystemExit(f"{path}: UE input section {section} is not supported")
            if value:
                notices.append(f"{path}: the Unreal input sections ({len(value)}) are not moved yet (Plume PUO48)")
            continue
        if key == "ConversionUtility":
            utility = (value or {}).get("ref", "") if isinstance(value, dict) else value
            if utility and utility not in CONVERSION_UTILITIES:
                raise SystemExit(f"{path}: UE conversion utility {utility} is not supported")
            if utility:
                notices.append(f"{path}: the Unreal conversion utility {utility.rsplit('.', 1)[-1]} is not moved yet "
                               "(Plume PU21 — 06.12.24)")
            continue
        if key in VERSION_DEFERRED:
            for subscription in value or []:
                if not (subscription.get("Definitions") or {}).get("ref", "").startswith(ENGINE_PARAMETER_DEFINITIONS):
                    raise SystemExit(f"{path}: UE parameter definitions {subscription} are not supported "
                                     "(Plume PUO47)")
            if value:
                names = ", ".join(subscription["Definitions"]["ref"].rsplit(".", 1)[-1] for subscription in value)
                notices.append(f"{path}: the Unreal parameter definitions subscriptions ({names}) are not moved yet "
                               "(Plume PUO47)")
            continue
        if key not in VERSION_DEFAULT_ONLY:
            raise SystemExit(f"{path}: unknown UE version field {key}")
        default = VERSION_DEFAULT_ONLY[key]
        if not (value == default if default is not None else is_default(value)):
            raise SystemExit(f"{path}: UE version field {key} has a value Plume does not move: {value!r}")
    for key, value in data["Version"].items():
        if key not in VERSION_STRUCT_KEYS:
            raise SystemExit(f"{path}: unknown UE version struct field {key}")
    if data["Version"].get("bIsVisibleInVersionSelector", True) is not True:
        raise SystemExit(f"{path}: a version hidden from the version selector is not supported")


def asset_path(ref, path):
    """UE object path "/Niagara/A/B.B" → library path "A/B"."""
    target = ref.split(".", 1)[0]
    if not target.startswith("/Niagara/"):
        raise SystemExit(f"{path}: reference outside /Niagara: {ref}")
    return target[len("/Niagara/"):]


def version_properties(script, script_props, data, ids):
    """Version properties of the source from the UE package (09.21.14 — the order keeps old sources byte same)."""
    path = script["path"]
    version = data["Version"]
    properties = {"version.major": int(version["MajorVersion"])}
    if version.get("MinorVersion"):
        properties["version.minor"] = int(version["MinorVersion"])
    properties["libraryVisibility"] = enum_entry(data.get("LibraryVisibility",
                                                          "ENiagaraScriptLibraryVisibility::Library"))
    if data.get("bSuggested"):
        properties["suggested"] = True
    for key, ue_key in (("category", "Category"), ("keywords", "Keywords"), ("description", "Description")):
        if text_of(data.get(ue_key)):
            properties[key] = text_of(data.get(ue_key))
    if "ModuleUsageBitmask" not in data:
        raise SystemExit(f"{path}: no UE module usage mask")
    properties["moduleUsageMask"] = int(data["ModuleUsageBitmask"])
    mode = enum_entry(data.get("NumericOutputTypeSelectionMode", "ENiagaraNumericOutputTypeSelectionMode::Largest"))
    if mode not in NUMERIC_OUTPUT_MODES:
        raise SystemExit(f"{path}: unknown numeric output selection mode {mode}")
    properties["numericOutputTypeSelection"] = mode
    # 변경 설명·제공 의존·필요 의존은 UE 버전 데이터 그대로다(06.12.20 PU4f3c — PUD106 꼴, 배열은 쉼표 목록).
    change = text_of(data.get("VersionChangeDescription"))
    if change:
        properties["changeNote"] = change
    provided = data.get("ProvidedDependencies") or []
    if any("," in name for name in provided):
        raise SystemExit(f"{path}: provided dependency name with a comma: {provided}")
    if provided:
        properties["providedDependencies"] = ",".join(provided)
    for index, dependency in enumerate(data.get("RequiredDependencies") or []):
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
        description = text_of(dependency.get("Description"))
        if description:
            properties[key + ".description"] = description
    # 폐기 추천·이유는 폐기일 때만 UE가 쓴다(NiagaraStackModuleItem.cpp 1002–1053 — PUD392).
    if data.get("bDeprecated"):
        properties["deprecated"] = True
        recommendation = (data.get("DeprecationRecommendation") or {}).get("ref", "")
        if recommendation:
            target = asset_path(recommendation, path)
            if target not in ids:
                raise SystemExit(f"{path}: the deprecation recommendation {target} has no engine script id")
            properties["deprecationRecommendation"] = ids[target][0]
        if text_of(data.get("DeprecationMessage")):
            properties["deprecationNote"] = text_of(data.get("DeprecationMessage"))
    # 실험 이유도 실험일 때만 UE가 쓴다(NiagaraStackModuleItem.cpp 1080–1099 — 폐기와 같은 규칙).
    if data.get("bExperimental"):
        properties["experimental"] = True
        if text_of(data.get("ExperimentalMessage")):
            properties["experimentalNote"] = text_of(data.get("ExperimentalMessage"))
    if text_of(data.get("NoteMessage")):
        properties["usageNote"] = text_of(data.get("NoteMessage"))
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


def convert_script(content, script, ids, ue_luts=None, warnings=None, notices=None):
    path = script["path"]
    asset_id, version_id = ids[path]
    versions = {}
    exports = read_exports(content / (path + ".uasset"), versions)
    script_props = ue_script_props(exports, path)
    data = ue_converted_version(script_props, path)
    check_metadata(path, exports, script_props, data, notices if notices is not None else [])
    usage = script_props.get("Usage", "ENiagaraScriptUsage::Function")
    if usage not in ROLES:
        raise SystemExit(f"{path}: UE usage {usage} is not a library script role")
    try:
        return convert({
            "engine": ENGINE, "content": content, "ue_exports": exports,
            "source": data["Source"]["ref"].rsplit(".", 1)[-1], "path": path, "role": ROLES[usage],
            "asset_id": asset_id, "version_id": version_id,
            "properties": version_properties(script, script_props, data, ids),
            "header": [f"{path.rsplit('/', 1)[-1]}: {script.get('header', SHAPE_HEADER)} "
                       f"({script.get('doc', SHAPE_DOC)})."],
            "ue_luts": ue_luts, "warnings": warnings,
            "niagara_version": versions.get(NIAGARA_CUSTOM_VERSION_GUID),
        })
    except ConvertError as error:
        raise SystemExit(f"{path}: {error}")


def check_names(ids_text):
    """Rocks names are unique ignoring case over SCRIPTS and the id header, and a SCRIPTS name is its table row's
    name (09.21.14 PUD396)."""
    rows = {path: name for name, path in re.findall(
        r'\{PlumeEngineScript(\w+)Id,\s*PlumeEngineScript\w+VersionId,\s*"/Engine/Plume/([^"]+)"', ids_text)}
    names = {}
    for name in re.findall(r"inline constexpr AssetId PlumeEngineScript(\w+)Id\b", ids_text):
        names.setdefault(name.lower(), set()).add(name)
    seen = {}
    for script in SCRIPTS:
        path, name = script["path"], script["name"]
        if path in rows and rows[path] != name:
            raise SystemExit(f"{path}: SCRIPTS name {name} is not the id table row name {rows[path]}")
        other = seen.setdefault(name.lower(), path)
        if other != path:
            raise SystemExit(f"{path} and {other} have the same name ignoring case: {name}")
        if path not in rows:
            names.setdefault(name.lower(), set()).add(name)
    clashes = sorted(sorted(spellings) for spellings in names.values() if len(spellings) > 1)
    if clashes:
        raise SystemExit(f"engine script names differ only in case: {clashes}")


def id_snippet(script):
    """C++ id constants and the table row of a new script (fresh UUIDs)."""
    name, path = script["name"], script["path"]

    def hex_pair():
        value = uuid.uuid4().hex
        return f"0x{value[:16]}ull, 0x{value[16:]}ull"

    return (f"// {name}({path} — 09.21.14절 PU8g4f): TODO 한 줄 설명.\n"
            f"inline constexpr AssetId PlumeEngineScript{name}Id{{Guid{{{hex_pair()}}}}};\n"
            f"inline constexpr Guid PlumeEngineScript{name}VersionId{{{hex_pair()}}};\n"
            f"    {{PlumeEngineScript{name}Id, PlumeEngineScript{name}VersionId, \"/Engine/Plume/{path}\",\n"
            f"     \"SourceArt/Plume/{path}.rplumescript\"}},")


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
    import_all = "--import-all" in args
    if import_all:
        args.remove("--import-all")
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
    check_names(IDS_HEADER.read_text(encoding="utf-8"))
    missing = [script for script in scripts if script["path"] not in ids]
    if missing:
        raise SystemExit("no PlumeEngineScriptIds.h row for these scripts; add the constants and rows (path order)"
                         " below:\n" + "\n".join(id_snippet(script) for script in missing))

    warnings = []
    for script in scripts:
        path = script["path"]
        text, node_count, edge_count = convert_script(content, script, ids, warnings=warnings, notices=warnings)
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

    if import_all and not commandlet:
        raise SystemExit("--import-all needs --import <RocksCommandlet.exe>")
    if commandlet and not dry:
        # --import-all: id 표의 모든 줄(손으로 쓴 원본 포함)을 같은 id로 다시 가져온다(타입 판이 오른 뒤 — 09.21.14).
        targets = sorted(ids) if import_all else [script["path"] for script in scripts]
        with tempfile.TemporaryDirectory() as project:
            (Path(project) / "Plume.rocksproject").write_text(PROJECT_FILE, encoding="utf-8")
            for path in targets:
                import_package(commandlet, project, path, ids[path][0])
                print(f"imported /Engine/Plume/{path}")


if __name__ == "__main__":
    main()
