"""Converts one UE Niagara script graph (uasset_reader exports) into a Rocks .rplumescript source.

Library use (from generate_library.py):
    from ue2plume import convert
    text, node_count, edge_count = convert(spec)

spec keys:
    engine       Rocks Engine dir (callee sources are read from <engine>/SourceArt/Plume)
    ue_exports   UE package exports (uasset_reader.read_exports)
    source       script source export to read, e.g. "NiagaraScriptSource_1"
    path         UE content path under /Niagara, e.g. "Functions/RandomPointInBox"
    role         "Function" or "Module"
    asset_id, version_id
    properties   version properties dict (version.major, libraryVisibility, category, ...)
    header       comment lines (without "// ")
    code         optional {UE custom HLSL node name: replacement code text}

Rules (06.12.18 PU4f2e): UE nodes are copied one by one in the UE graph Nodes array order (same-name
Input nodes keep UE order — the first one wins in UE FindInputNodes), reroutes are skipped (edges
go through them), comments are skipped, static switch variables become static Input nodes, and
propagated static switch parameters become edges from those Input nodes to the call pins. A hidden
auto-bind Parameter Input becomes a SystemConstant read only when its name is in the Rocks engine
constant table; other usages keep the UE value. An empty UE default on an unlinked literal pin is the
zero of the pin type on every node kind.

Rules (06.12.20 PUD117): UE static pin categories (StaticType·StaticEnum) make MapGet outputs and OutputTag
inputs static; an Op is either all static (Rocks static folding) or a ConvertError. A Select whose stored
selector type is unreadable takes the Selector pin type (both present must match). A Binding variable without a
binding name keeps only defaultMode. NiagaraNodeOutputTag becomes Plume.OutputTag. Tests: ue2plume_tests.py.

Rules (06.12.24 PUD128): function output node pins take the Outputs names in order (UE matches them by index). A
call name that repeats an earlier call name in the graph (case ignored) becomes the next free UE GetUniqueName
name; when the name could change the result (callee or a call nested in it uses Module aliases, a map name in
this graph uses it, port call) or UE would read it apart (_<number> FName suffix) it is a ConvertError.
"""
import base64
import json
import re
import struct
import uuid
from pathlib import Path

ZERO_GUID = "00000000-0000-0000-0000-000000000000"
NAMESPACE = uuid.UUID("7d0c6f1e-4b8a-4c52-9a51-3f3a2c1e5b70")
# int32 range of a UE int pin default.
INT_MIN = -(2 ** 31)
INT_MAX = 2 ** 31 - 1
# Most digits UE ParseNumberFromName reads as an FName number.
FNAME_MAX_DIGITS = 10
# C iswspace set that UE Atoi and TChar::IsWhitespace skip, and the Atoi prefix (whitespace, sign, ASCII digits).
UE_WHITESPACE = " \t\n\v\f\r"
UE_INT_PREFIX = re.compile(r"[ \t\n\v\f\r]*([+-]?)([0-9]*)")

UE_TYPES = {
    "NiagaraFloat": "float", "NiagaraInt32": "int", "NiagaraBool": "bool", "Vector3f": "vec3",
    "Vector": "vec3", "Vector2f": "vec2", "Vector2D": "vec2", "Vector4f": "vec4", "Vector4": "vec4",
    "LinearColor": "color", "Quat4f": "quat", "Quat": "quat", "NiagaraPosition": "position",
    "NiagaraNumeric": "genericNumeric", "NiagaraMatrix": "matrix", "NiagaraParameterMap": "parameterMap",
    "NiagaraID": "id",
}
UE_ENUMS = {
    "ENiagaraCoordinateSpace": "PlumeCoordinateSpace", "ENiagaraRandomnessMode": "PlumeRandomnessMode",
    "ENiagaraRandomnessEvaluation": "PlumeRandomnessEvaluation", "ENiagara_LifetimeMode": "PlumeLifetimeMode",
    "ENiagara_PositionInitializationMode": "PlumePositionInitializationMode",
    "ENiagara_MassInitializationMode": "PlumeMassInitializationMode",
    "ENiagara_ColorInitializationMode": "PlumeColorInitializationMode",
    "ENiagaraChannelCorrelation": "PlumeChannelCorrelation", "ENiagara_SizeScaleMode": "PlumeSizeScaleMode",
    "ENiagara_UVFlippingMode": "PlumeUvFlippingMode", "ENiagara_SpriteRotationMode": "PlumeSpriteRotationMode",
    "ENiagara_UnsetDirectSet": "PlumeUnsetDirectSet", "ENiagara_UnsetDirectSetRandom": "PlumeUnsetDirectSetRandom",
    "ENiagara_AngleInput": "PlumeAngleInput", "ENiagara_VelocityMode": "PlumeVelocityMode",
    "ENiagara_RotationMode": "PlumeRotationMode", "ENiagara_ScaleMode": "PlumeScaleMode",
    "ENiagara_OffsetMode": "PlumeOffsetMode", "ENiagara_TransformType": "PlumeTransformType",
    "ENiagara_TransformOrder": "PlumeTransformOrder", "ENiagara_LocationShapes": "PlumeLocationShapes",
    "ENiagaraSphereDistributionMode": "PlumeSphereDistributionMode",
    "ENiagaraExpansionMode": "PlumeExpansionMode", "ENiagara_CylinderMode": "PlumeCylinderMode",
    "ENiagara_ConeMode": "PlumeConeMode", "ENiagara_BoxPlaneMode": "PlumeBoxPlaneMode",
    "ENiagaraRingDiscMode": "PlumeRingDiscMode", "ENiagaraShapeTorusMode": "PlumeShapeTorusMode",
    "ENiagaraTorusDistributionMode": "PlumeTorusDistributionMode",
    "ENiagara_AttributeSamplingApplyOutput": "PlumeAttributeSamplingApplyOutput",
    "ENiagaraHSVToRGBInputSelector": "PlumeHsvToRgbInput",
    "ENiagaraCompileUsageStaticSwitch": "PlumeCompileUsage", "ENiagaraScriptContextStaticSwitch": "PlumeScriptContext",
    "ENiagaraSimTarget": "PlumeSimTarget",
    "ENiagaraExecutionState": "PlumeExecutionState", "ENiagara_ScaleSpriteSize": "PlumeScaleSpriteSize",
    "ENiagara_SubUVLookupModeV2": "PlumeSubUvLookupModeV2",
    "ENiagara_AutomaticManual": "PlumeAutomaticManual",
    "ENiagaraMeshOrSprite": "PlumeMeshOrSprite",
    "ENiagara_FPSPlayrate": "PlumeFpsPlayrate",
    "ENiagara_WrapClamp": "PlumeWrapClamp",
    "ENiagaraExecutionStateSource": "PlumeExecutionStateSource",
    "ENiagaraExecutionStateManagement": "PlumeExecutionStateManagement",
    "ENiagaraEmitterLifeCycleMode": "PlumeEmitterLifeCycleMode",
    "ENiagaraEmitterScalabilityMode_Limited": "PlumeEmitterScalabilityModeLimited",
    "ENiagaraInactiveMode": "PlumeInactiveMode",
    "ENiagara_EmitterStateOptions": "PlumeEmitterStateOptions",
    "ENiagara_InfiniteLoopDuration": "PlumeInfiniteLoopDuration",
    "ENiagaraSystemInactiveMode": "PlumeSystemInactiveMode",
    # 렌더러 정보 포트 출력 enum(09.14.2 PU8f3 — 엔진 enum 테이블).
    "ENiagaraRendererSourceDataMode": "PlumeRendererSourceMode",
    "ENiagaraSpriteAlignment": "PlumeSpriteAlignment",
    "ENiagaraSpriteFacingMode": "PlumeSpriteFacing",
    # Camera 포트 GetSplitscreenInfo 출력 enum(09.18.9 PU8g1 — EnginePlume 엔진 enum 테이블).
    "ESplitScreenType": "PlumeSplitScreenType", "ENiagaraOrientationAxis": "PlumeOrientationAxis",
    # 정적·스켈레탈 메시 모듈 enum(9.20.12 PU8g3d — 라이브러리 enum 여섯).
    "ENiagara_StaticSamplingMode": "PlumeStaticMeshSamplingMode",
    "ENiagara_StaticSocketMode": "PlumeStaticMeshSocketMode",
    "ENiagara_StaticTriangleMode": "PlumeStaticMeshTriangleMode",
    "ENiagara_StaticVertexMode": "PlumeStaticMeshVertexMode",
    "ENiagaraSkelMeshPositionSamplingMode": "PlumeSkeletalMeshPositionSamplingMode",
    "ENiagaraSkelMeshTransforms": "PlumeSkeletalMeshTransforms",
    # SkeletalMesh 원본 열여섯·템플릿 하나가 쓰는 enum(9.21.11 PU8g4e — 값은 UE 표 차례).
    "ENiagaraBoneSamplingMode": "PlumeBoneSamplingMode",
    "ENiagaraBoneSocketSamplingMode": "PlumeBoneSocketSamplingMode",
    "ENiagaraMeshTransforms": "PlumeMeshTransforms",
    "ENiagaraSkelSamplingModeFull": "PlumeSkeletalMeshSamplingModeFull",
    "ENiagaraSocketSamplingMode": "PlumeSocketSamplingMode",
    "ENiagaraTriangleSamplingMode": "PlumeTriangleSamplingMode",
    "ENiagaraVertexSamplingMode": "PlumeVertexSamplingMode",
    "ENiagaraSkeletalSpawning": "PlumeSkeletalSpawning",
    "ENiagaraMeshSamplingMode": "PlumeMeshSamplingMode",
    "ENiagaraMeshSurfaceSamplingMode": "PlumeMeshSurfaceSamplingMode",
    # CollisionQuery 포트 채널(9.22.3 PU8g5 — EnginePlume 엔진 enum 테이블, UE 값 0–63 그대로).
    "ECollisionChannel": "PlumeCollisionChannel",
    # 채널 읽기 포트 생성 함수 입력(12.15.13 PU11c1c — EnginePlume 엔진 enum 테이블, UE 이름·차례).
    "ENDIDataChannelSpawnMode": "PlumeChannelSpawnMode",
    "ENDIDataChannelSpawnScaleMode": "PlumeChannelSpawnScaleMode",
    "ENiagaraConditionalOperator": "PlumeConditionalOperator",
}
# 패키지가 없는 UE C++ enum의 항목 이름(차례 = 값): NiagaraTypes.h 582·632, NiagaraCommon.h 1173·1189.
NATIVE_ENUMS = {
    "ENiagaraCoordinateSpace": ["Simulation", "World", "Local"],
    "ENiagaraCompileUsageStaticSwitch": ["Spawn", "Update", "Event", "SimulationStage", "Default"],
    "ENiagaraScriptContextStaticSwitch": ["System", "Emitter", "Particle"],
    "ENiagaraSimTarget": ["CPUSim", "GPUComputeSim"],
    "ENiagaraExecutionState": ["Active", "Inactive", "InactiveClear", "Complete", "Disabled"],
    # NiagaraTypes.h 569·600(06.12.24 PU4f5c — Management의 숨긴 Num은 개수 마커라 뺀다).
    "ENiagaraExecutionStateSource": ["Scalability", "Internal", "Owner", "InternalCompletion"],
    "ENiagaraExecutionStateManagement": ["Awaken", "SleepAndLetParticlesFinish", "SleepAndClearParticles",
                                         "KillImmediately", "KillAfterParticlesFinish"],
    # NiagaraCommon.h 1332(소스 모드)·NiagaraSpriteRendererProperties.h(정렬·facing — 09.14.2 PU8f3).
    "ENiagaraRendererSourceDataMode": ["Particles", "Emitter"],
    "ENiagaraSpriteAlignment": ["Unaligned", "VelocityAligned", "CustomAlignment", "Automatic"],
    "ENiagaraSpriteFacingMode": ["FaceCamera", "FaceCameraPlane", "CustomFacingVector", "FaceCameraPosition",
                                 "FaceCameraDistanceBlend", "Automatic"],
    # ViewportSplitScreen.h 21(09.18.9 PU8g1 — 끝의 SplitTypeCount는 개수 마커라 뺀다).
    "ESplitScreenType": ["None", "TwoPlayer_Horizontal", "TwoPlayer_Vertical", "ThreePlayer_FavorTop",
                         "ThreePlayer_FavorBottom", "ThreePlayer_Vertical", "ThreePlayer_Horizontal",
                         "ThreePlayer_Grid", "FourPlayer_Grid", "FourPlayer_Vertical", "FourPlayer_Horizontal"],
    # NiagaraTypes.h 656(DebugDraw 지속 원기둥 축 — 09.19.9 PU8g2).
    "ENiagaraOrientationAxis": ["XAxis", "YAxis", "ZAxis"],
    # NiagaraDataInterfaceDataChannelRead.h 32·48, NiagaraCommon.h 1941(12.15.13 PU11c1c — 끝의 숨은 Max는 개수
    # 마커라 뺀다. 기본값 Max는 "unknown enum default"다).
    "ENDIDataChannelSpawnMode": ["Override", "Accumulate", "None"],
    "ENDIDataChannelSpawnScaleMode": ["Override", "Scale"],
    "ENiagaraConditionalOperator": ["Equals", "NotEqual", "LessThan", "LessThanOrEqual", "GreaterThan",
                                    "GreaterThanOrEqual"],
    # EngineTypes.h 1098(9.22.3 PU8g5 — 값 0–63, Rocks 이름은 ECC_를 뗀 것). 끝의 ECC_OverlapAll_Deprecated(64)·
    # ECC_MAX(65)는 대응이 없다(COLLISION_CHANNEL_UNMAPPED).
    "ECollisionChannel": ["ECC_WorldStatic", "ECC_WorldDynamic", "ECC_Pawn", "ECC_Visibility", "ECC_Camera",
                          "ECC_PhysicsBody", "ECC_Vehicle", "ECC_Destructible"]
                         + [f"ECC_EngineTraceChannel{index}" for index in range(1, 7)]
                         + [f"ECC_GameTraceChannel{index}" for index in range(1, 51)],
}
# C++ enum 항목의 UMETA(DisplayName)이다(UE UEnum::GetDisplayNameTextByIndex — static switch 케이스 핀 이름). 없는
# 항목은 UE처럼 FName::NameToDisplayString(항목 이름)이다(case_name은 빈칸·밑줄을 빼고 견준다). 프로젝트 충돌
# 설정이 이름을 붙인 게임 채널(UCollisionProfile이 DisplayName을 고친다)은 알 수 없어 "unknown enum case"다.
NATIVE_ENUM_DISPLAY = {
    "ECollisionChannel": {f"ECC_{name}": name for name in (
        "WorldStatic", "WorldDynamic", "Pawn", "Visibility", "Camera", "PhysicsBody", "Vehicle", "Destructible")},
}
# 대응하는 Rocks 채널이 없는 UE ECollisionChannel 항목이다(9.22.7 — ConvertError).
COLLISION_CHANNEL_UNMAPPED = ("ECC_OverlapAll_Deprecated", "ECC_MAX")
# C++로 옮긴 옛 콘텐츠 enum의 기본값 문자열 대응(DefaultNiagara.ini EnumRedirects ValueChanges — UE
# UEnum::GetIndexByNameString이 CoreRedirects로 푼다, 06.12.24 PUD126): C++ enum 이름 → {옛 이름: 항목}.
ENUM_VALUE_REDIRECTS = {
    "ENiagaraCoordinateSpace": {"NewEnumerator0": "Simulation", "NewEnumerator1": "World",
                                "NewEnumerator2": "Local", "NewEnumerator3": "Max"},
    "ENiagaraExecutionStateManagement": {
        "NewEnumerator0": "Awaken", "NewEnumerator1": "SleepAndLetParticlesFinish",
        "NewEnumerator2": "SleepAndClearParticles", "NewEnumerator3": "KillImmediately",
        "NewEnumerator4": "KillAfterParticlesFinish"},
}
DATA_INTERFACE_PREFIX = "NiagaraDataInterface"
# Plume.Call·Plume.Convert 출력이 입력과 같은 이름이면 핀 키에 붙는 접미다(PlumeCallSharedOutputPinSuffix — PUD100·PUD115).
SHARED_OUTPUT_SUFFIX = "#Out"
# 노출 판이 아닌 UE 버전을 고른 호출(06.12.19 PUD110): (피호출 경로, UE 버전 Guid) → 처리.
# rename: UE 핀 → 노출 판 핀, drop: 노출 판에 없는 (방향, 핀)(연결이 있으면 확인 또는 오류 — 같은 이름의 입력·출력이
# 있을 수 있어 방향까지 본다), retype: 노출 판 핀 타입
# (연결이 있으면 오류 — vec3 → position Convert 규칙은 쓰는 호출이 생길 때 넣는다), inline: 그 버전 그래프를 펼침.
OLD_VERSIONS = {
    ("Functions/Localspace/TransformVector", "E2FA8534416015E3F1F21E9E9155CE60"): {"drop": [("in", "InputMap")]},
    ("Functions/Localspace/TransformPosition", "DEFB239040459867E846A4A9D85E0AC1"): {
        "rename": {"InPosition": "Position", "OutPosition": "Position"}, "drop": [("in", "InputMap")],
        "retype": {"InPosition": "position", "OutPosition": "position"}},
    ("Functions/DirectionAndLengthSafe", "25933E6F43129927B4A40B91DF6E2B1E"): {
        "rename": {"V": "Vector", "Fallback": "Fallback Vector"}, "drop": [("in", "Fallback Length")]},
    ("Functions/NormalizedExecutionIndex", "BEFABE4947FE3C7A200F37859488418C"): {"inline": True},
    # 1.0은 2.0과 핀 이름·식이 같고 Plane Point·TriangleCenter가 Vector3f다(2.0은 Position — 09.21.14 규칙 2).
    ("Functions/V2/FindPlaneNormal", "AF29DEF34712E8BB960473AD5B65E372"): {
        "retype": {"Plane Point 1": "position", "Plane Point 2": "position", "Plane Point 3": "position",
                   "TriangleCenter": "position"}},
    # 1.0과 노출 1.1은 핀과 식이 같다(1.1은 같은 단위 AngleUnitConverter를 거칠 뿐 — 09.21.14 규칙 8).
    ("Functions/Rotation/XYZRotationToQuaternion", "AD28D47F44AD2612D8E6F9A08C359A77"): {},
    # 1.0은 노출 1.1과 그래프가 다르다(1.1은 위치 입력·SaturateFloat·Select, 1.0은 vec3 입력·If — 9.23.5 PU8h3,
    # ScaleAttributesByCameraDistance가 1.0을 부른다). UE가 부르는 1.0 그래프를 그대로 펼친다.
    ("Functions/NormalizeDistanceRange", "12512CE44F87DA1B105BF6A023F01206"): {"inline": True},
}
# UE 변수 목록에만 있고 피호출 그래프에 노드가 없어 Rocks 인터페이스에 넣지 않은 호출 핀(06.12.15절·06.12.16절).
# 호출 노드의 이 핀과 그 전파는 값이 아무 데도 닿지 않으므로 버린다(연결이 있으면 오류).
INTERFACE_ONLY_PINS = {
    ("Functions/Rotation/TransformStack/TransformStack_Rotation", "in", "Rotation Angle Type"),
}
# 커브 DI class → (Rocks 포트 class, [(UE 커브 칸, Rocks 커브 칸)], UE ExposedName 기본값)(09.11.9 PU8e2).
# 대응이 없는 DI 타입은 BLOCKED_PORTS(막힌 포트 마커 — PUD112)이고 그 하위 객체는 ConvertError다.
CURVE_PORTS = {
    "NiagaraDataInterfaceCurve": ("CurvePort", [("Curve", "curve")], "Float Curve"),
    "NiagaraDataInterfaceVector2DCurve": (
        "Vector2CurvePort", [("XCurve", "xCurve"), ("YCurve", "yCurve")], "Vector2 Curve"),
    "NiagaraDataInterfaceVectorCurve": (
        "VectorCurvePort", [("XCurve", "xCurve"), ("YCurve", "yCurve"), ("ZCurve", "zCurve")], "Vector3 Curve"),
    "NiagaraDataInterfaceVector4Curve": (
        "Vector4CurvePort", [("XCurve", "xCurve"), ("YCurve", "yCurve"), ("ZCurve", "zCurve"), ("WCurve", "wCurve")],
        "Vector4 Curve"),
    "NiagaraDataInterfaceColorCurve": (
        "ColorCurvePort", [("RedCurve", "redCurve"), ("GreenCurve", "greenCurve"), ("BlueCurve", "blueCurve"),
                           ("AlphaCurve", "alphaCurve")], "Color Curve"),
}
CURVE_PORT_CLASSES = {item[0] for item in CURVE_PORTS.values()}
# 데이터만 쓰는 DI class → Rocks 포트 class(09.12.6 PU8f1). 칸 변환은 convert_data_port다.
DATA_PORTS = {"NiagaraDataInterfaceCurlNoise": "CurlNoisePort",
              "NiagaraDataInterfaceEmitterProperties": "EmitterPropertiesPort",
              "NiagaraDataInterfaceSpriteRendererInfo": "SpriteRendererInfoPort",
              "NiagaraDataInterfaceMeshRendererInfo": "MeshRendererInfoPort",
              "NiagaraDataInterfaceExport": "ExportPort",
              "NiagaraDataInterfaceParticleRead": "ParticleReadPort",
              "NiagaraDataInterfaceCamera": "CameraPort",
              "NiagaraDataInterfaceDebugDraw": "DebugDrawPort",
              "NiagaraDataInterfaceStaticMesh": "StaticMeshPort",
              "NiagaraDataInterfaceSkeletalMesh": "SkeletalMeshPort",
              "NiagaraDataInterfaceCollisionQuery": "CollisionQueryPort",
              "NiagaraDataInterfaceDataChannelRead": "ChannelReadPort",
              "NiagaraDataInterfaceDataChannelWrite": "ChannelWritePort",
              # UE 예제 플러그인 ExampleCustomDataInterface의 DI다(9.23.4 PU8h2 — Rocks는 PlumeMousePositionSample 플러그인).
              "NiagaraDataInterfaceMousePosition": "MousePositionPort"}
# 렌더러 정보 DI class → 렌더러 참조 UE 칸(09.14.11 PU8f3). 스크립트 원본은 렌더러가 없어 빈 참조만 옮긴다.
RENDERER_INFO_FIELDS = {"NiagaraDataInterfaceSpriteRendererInfo": "SpriteRenderer",
                        "NiagaraDataInterfaceMeshRendererInfo": "MeshRenderer"}
# 배열 DI class → (Rocks 포트 class, UE 값 칸, 원소 꼴)(09.13.8 PU8f2). 꼴은 convert_array_element가 읽는다.
ARRAY_PORTS = {
    "NiagaraDataInterfaceArrayFloat": ("FloatArrayPort", "FloatData", "float"),
    "NiagaraDataInterfaceArrayFloat2": ("Vector2ArrayPort", "FloatData", "vec2"),
    "NiagaraDataInterfaceArrayFloat3": ("VectorArrayPort", "FloatData", "vec3"),
    "NiagaraDataInterfaceArrayPosition": ("PositionArrayPort", "PositionData", "position"),
    "NiagaraDataInterfaceArrayFloat4": ("Vector4ArrayPort", "FloatData", "vec4"),
    "NiagaraDataInterfaceArrayColor": ("ColorArrayPort", "ColorData", "color"),
    "NiagaraDataInterfaceArrayQuat": ("QuatArrayPort", "QuatData", "quat"),
    "NiagaraDataInterfaceArrayMatrix": ("MatrixArrayPort", "MatrixData", "matrix"),
    "NiagaraDataInterfaceArrayInt32": ("Int32ArrayPort", "IntData", "int32"),
    "NiagaraDataInterfaceArrayUInt8": ("UInt8ArrayPort", "IntData", "uint8"),
    "NiagaraDataInterfaceArrayBool": ("BoolArrayPort", "BoolData", "bool"),
    "NiagaraDataInterfaceArrayNiagaraID": ("IdArrayPort", "IntData", "id"),
}
DATA_PORTS |= {ue: item[0] for ue, item in ARRAY_PORTS.items()}
# 아직 포트가 없는 DI class → (계획한 Rocks 포트 class, 9.4절 등급)(막힌 포트 마커 — PUD112, 9.23.5 PU8h3).
# 이 테이블의 DI 타입은 그 포트 단계까지 dataPort이고, 테이블에도 DATA_PORTS·CURVE_PORTS에도 없는 DI는
# ConvertError다(조용한 대체 금지 — PUD350). 등급은 B·C·later(물·머리카락·Chaos — 각 기능 모듈 몫)뿐이고
# 등급 A는 모두 대응이 있다(ue2plume_tests의 test_blocked_ports가 본다). MRQ는 제외(1.4절)라 이 테이블에도 없고,
# UE 예제 플러그인 MousePosition은 DATA_PORTS에 대응이 있다(9.23.4 PU8h2 — 플러그인 PlumeMousePositionSample).
BLOCKED_PORTS = {
    "NiagaraDataInterfaceArrayDistributionInt": ("ArrayIntDistributionPort", "B"),
    "NiagaraDataInterfaceTexture": ("TexturePort", "B"),
    "NiagaraDataInterfaceCubeTexture": ("CubeTexturePort", "B"),
    "NiagaraDataInterface2DArrayTexture": ("Texture2DArrayPort", "B"),
    "NiagaraDataInterfaceVolumeTexture": ("VolumeTexturePort", "B"),
    "NiagaraDataInterfaceRenderTarget2D": ("RenderTarget2DPort", "B"),
    "NiagaraDataInterfaceRenderTarget2DArray": ("RenderTarget2DArrayPort", "B"),
    "NiagaraDataInterfaceRenderTargetCube": ("RenderTargetCubePort", "B"),
    "NiagaraDataInterfaceRenderTargetVolume": ("RenderTargetVolumePort", "B"),
    "NiagaraDataInterfaceIntRenderTarget2D": ("IntRenderTarget2DPort", "B"),
    "NiagaraDataInterfaceGrid2DCollection": ("Grid2DPort", "B"),
    "NiagaraDataInterfaceGrid2DCollectionReader": ("Grid2DReaderPort", "B"),
    "NiagaraDataInterfaceGrid3DCollection": ("Grid3DPort", "B"),
    "NiagaraDataInterfaceGrid3DCollectionReader": ("Grid3DReaderPort", "B"),
    "NiagaraDataInterfaceNeighborGrid3D": ("NeighborGrid3DPort", "B"),
    "NiagaraDataInterfaceNeighborQuery": ("NeighborQueryPort", "B"),
    "NiagaraDataInterfaceRasterizationGrid3D": ("RasterGrid3DPort", "B"),
    "NiagaraDataInterfaceSimpleCounter": ("SimpleCounterPort", "B"),
    "NiagaraDataInterfaceMemoryBuffer": ("MemoryBufferPort", "B"),
    "NiagaraDataInterfaceSpline": ("SplinePort", "B"),
    "NiagaraDataInterfacePhysicsAsset": ("PhysicsAssetPort", "B"),
    "NiagaraDataInterfaceRigidMeshCollisionQuery": ("RigidMeshCollisionPort", "B"),
    "NiagaraDataInterfaceSocketReader": ("SocketReaderPort", "B"),
    "NiagaraDataInterfaceActorComponent": ("ActorComponentPort", "B"),
    "NiagaraDataInterfaceUObjectPropertyReader": ("PropertyReaderPort", "B"),
    "NiagaraDataInterfaceConsoleVariable": ("ConsoleVariablePort", "B"),
    "NiagaraDataInterfacePlatformSet": ("PlatformSetPort", "B"),
    "NiagaraDataInterfaceOcclusion": ("OcclusionPort", "B"),
    "NiagaraDataInterfaceGBuffer": ("SceneBufferPort", "B"),
    # PU15로 옮김(PlumeVectorField 자산과 함께 — PUD516).
    "NiagaraDataInterfaceVectorField": ("VectorFieldPort", "C"),
    "NiagaraDataInterfacePropertyInterface": ("PropertyInterfacePort", "C"),
    "NiagaraDataInterfaceStaticMeshIndirect": ("StaticMeshIndirectPort", "C"),
    "NiagaraDataInterfaceArrayMesh": ("ArrayMeshPort", "C"),
    "NiagaraDataInterfaceDynamicMesh": ("DynamicMeshPort", "C"),
    "NiagaraDataInterfaceLandscape": ("TerrainPort", "C"),
    "NiagaraDataInterfaceAudioSpectrum": ("AudioSpectrumPort", "C"),
    "NiagaraDataInterfaceAudioOscilloscope": ("AudioOscilloscopePort", "C"),
    "NiagaraDataInterfaceAudioPlayer": ("AudioPlayerPort", "C"),
    "NiagaraDataInterfaceDataTable": ("DataTablePort", "C"),
    "NiagaraDataInterfaceVirtualTexture": ("VirtualTexturePort", "C"),
    "NiagaraDataInterfaceVirtualTextureSample": ("VirtualTextureSamplePort", "C"),
    "NiagaraDataInterfaceSparseVolumeTexture": ("SparseVolumeTexturePort", "C"),
    "NiagaraDataInterfaceVolumeCache": ("VolumeCachePort", "C"),
    "NiagaraDataInterfaceSceneCapture2D": ("SceneCapture2DPort", "C"),
    "NiagaraDataInterfaceAsyncGpuTrace": ("AsyncGpuTracePort", "C"),
    "NiagaraDataInterfaceSimCacheReader": ("RecordingReaderPort", "C"),
    "NiagaraDataInterfaceMaterialInstanceDynamic": ("MaterialInstancePort", "C"),
    "NiagaraDataInterfaceMaterialParameterCollection": ("MaterialCollectionPort", "C"),
    "NiagaraDataInterfaceWater": ("WaterPort", "later"),
    "NiagaraDataInterfaceHairStrands": ("HairStrandsPort", "later"),
    "NiagaraDataInterfaceVelocityGrid": ("HairVelocityGridPort", "later"),
    "NiagaraDataInterfacePressureGrid": ("HairPressureGridPort", "later"),
    "NiagaraDataInterfaceChaosDestruction": ("ChaosDestructionPort", "later"),
    "NiagaraDataInterfaceGeometryCollection": ("GeometryCollectionPort", "later"),
    "NiagaraDataInterfacePhysicsField": ("PhysicsFieldPort", "later"),
}
# 막힌 포트 테이블이 받는 등급이다(9.4절 등급 B 이하 — PU9 이후 단계).
BLOCKED_PORT_TIERS = ("B", "C", "later")
# 배열 DI가 읽지 않는 칸: UE PostLoad가 편집 칸에서 다시 만드는 Internal* 유도 칸이다.
ARRAY_IGNORED_FIELDS = ("InternalFloatData", "InternalQuatData", "InternalMatrixData", "InternalIntData")
# UE ENiagaraGpuSyncMode 글 → Rocks PlumeGpuSyncMode 열거자(같은 이름).
UE_GPU_SYNC_MODES = {f"ENiagaraGpuSyncMode::{mode}": mode
                     for mode in ("None", "SyncCpuToGpu", "SyncGpuToCpu", "SyncBoth")}
# UE ENDIExport_GPUAllocationMode 글 → Rocks PlumeExportGpuAllocationMode 열거자(같은 이름 — 09.15.10 PU8f4).
UE_EXPORT_GPU_MODES = {f"ENDIExport_GPUAllocationMode::{mode}": mode for mode in ("FixedSize", "PerParticle")}
# UE UObject 타입 참조다(Export handler binding의 타입 — UE 생성자가 UObject로 정한다).
UE_OBJECT_TYPE = "/Script/CoreUObject.Object"
# UE int 타입 참조다(StaticMesh LODIndexUserParameter의 타입 — UE 생성자가 GetIntDef로 정한다).
UE_INT_TYPE = "/Script/Niagara.NiagaraInt32"
# binding 타입 오류 글의 타입 이름이다.
UE_TYPE_LABELS = {UE_OBJECT_TYPE: "UObject", UE_INT_TYPE: "int"}
# UE ENDIStaticMesh_SourceMode 글 → Rocks PlumeStaticMeshSourceMode 열거자(같은 이름 — 9.20.12 PU8g3d).
UE_STATIC_MESH_SOURCE_MODES = {f"ENDIStaticMesh_SourceMode::{mode}": mode
                               for mode in ("Default", "Source", "AttachParent", "DefaultMeshOnly",
                                            "MeshParameterBinding")}
# StaticMesh DI 값 칸 → (Rocks 칸, 생략된 태그의 UE 기본값 — UNiagaraDataInterfaceStaticMesh 칸 초기값).
STATIC_MESH_PORT_FLAGS = {"bCaptureTransformsPerFrame": ("captureTransformsPerFrame", True),
                          "bUsePhysicsBodyVelocity": ("usePhysicsBodyVelocity", False),
                          "bAllowSamplingFromStreamingLODs": ("allowSamplingFromStreamingLods", False)}
STATIC_MESH_PORT_INTS = {"LODIndex": ("lodIndex", 0), "InstanceIndex": ("instanceIndex", -1)}
# 메시 참조 칸 — 경로가 있으면 ConvertError(PUD360). 빈 참조는 칸을 내지 않는다(빈 soft 참조가 기본값).
STATIC_MESH_PORT_MESHES = ("PreviewMesh", "DefaultMesh")
# 레벨 Actor 참조 칸 — 값이 있으면 Warning 뒤 비운다(9.20.12). Source_DEPRECATED는 UE PostLoad가 옮기는 옛 칸이다.
STATIC_MESH_PORT_ACTORS = ("SoftSourceActor", "Source_DEPRECATED")
# 저장 값이 아닌 칸(Transient) — 있으면 무시한다.
STATIC_MESH_PORT_IGNORED = ("SourceComponent", "ChangeId")
# 판 0 함수 이름 → 지금 이름(UE UpgradeFunctionCall 2556–2575 — StaticMeshPortDesc.cpp VersionZeroRenames 미러).
STATIC_MESH_V0_RENAMES = {
    "RandomSection": "DeprecatedRandomSection", "RandomTriCoord": "DeprecatedRandomTriCoord",
    "RandomTriCoordOnSection": "DeprecatedRandomTriCoordOnSection",
    "GetVertexPosition": "DeprecatedGetVertexPosition", "GetVertexPositionWS": "DeprecatedGetVertexPositionWS",
    "GetTriPosition": "DeprecatedGetTriPosition", "GetTriPositionWS": "DeprecatedGetTriPositionWS",
    "GetTriNormal": "DeprecatedGetTriNormal", "GetTriNormalWS": "DeprecatedGetTriNormalWS",
    "GetTriTangents": "DeprecatedGetTriTangents", "GetTriTangentsWS": "DeprecatedGetTriTangentsWS",
    "GetTriColor": "DeprecatedGetTriColor", "GetTriUV": "DeprecatedGetTriUV",
    "GetTriPositionAndVelocityWS": "DeprecatedGetTriPositionAndVelocityWS",
    "GetMeshLocalToWorldInverseTransposed": "GetLocalToWorldInverseTransposed",
}
# 판 올리기 뒤 이름으로 본 PUD349 함수(결과가 UE와 일부러 다를 수 있는 함수 — 9.20.7절 고침 자리). WS 함수는
# SetInstanceIndex 범위 밖 변환·역전치·기저, 소켓은 크기와 빈 필터 목록, 섹션은 한 번 찾기와 삼각형 0 섹션,
# GetMeshBounds는 SetInstanceIndex 범위 밖 변환의 OwnerToMeshVector다. 포트 단위 고침(CVar LOD 하한 max)은 모든
# 함수에 닿아 함수 목록으로 알리지 않는다(9.20.12절).
STATIC_MESH_PUD349_FUNCTIONS = frozenset((
    "GetVertexWS", "GetVertexWSInterpolated", "GetTriangleWS", "GetTriangleWSInterpolated",
    "GetFilteredTriangleAt", "GetUnfilteredTriangleAt",
    "GetSocketTransformWS", "GetSocketTransformWSInterpolated", "GetFilteredSocketTransformWS",
    "GetFilteredSocketTransformWSInterpolated", "GetUnfilteredSocketTransform", "GetUnfilteredSocketTransformWS",
    "GetUnfilteredSocketTransformWSInterpolated", "GetUnfilteredSocket", "RandomUnfilteredSocket",
    "GetSectionTriangleAt", "RandomFilteredSection", "RandomUnfilteredSection", "DeprecatedRandomSection",
    "GetMeshBounds", "GetMeshBoundsWS", "GetLocalToWorld", "GetLocalToWorldInverseTransposed", "SetInstanceIndex",
    "DeprecatedGetVertexPositionWS", "DeprecatedGetTriPositionWS", "DeprecatedGetTriPositionAndVelocityWS",
    "DeprecatedGetTriNormalWS", "DeprecatedGetTriTangentsWS", "GetTriangleCoordAtUV", "GetTriangleCoordInAabb",
))
# UE에 서명·CPU 결합·GPU HLSL이 모두 없는 VC 필터 함수(판 올리기 전·뒤 이름 — PUD353).
STATIC_MESH_VC_FILTER_FUNCTIONS = ("RandomTriCoordUsingVertexColorFilter",
                                   "DeprecatedRandomTriCoordUsingVertexColorFilter")
# CollisionQuery DI의 CPU 함수다(9.22.2 PU8g5). 나머지(깊이·거리장·광선 추적 GPU 함수)는 PU9까지 서술에 없다.
COLLISION_QUERY_FUNCTIONS = ("PerformCollisionQuerySyncCPU", "PerformCollisionQueryAsyncCPU")
# 채널 DI 함수 → 판(UE GetFunctionsInternal — 12.15.13 PU11c1c). SpawnConditional만 판 1(EmitterIDParameter)이고
# 판 0(Initial)은 Emitter ID 핀이 없어 ConvertError다.
CHANNEL_READ_FUNCTIONS = {"Num": 0, "Read": 0, "Consume": 0, "GetNDCSpawnData": 0, "SpawnConditional": 1,
                          "SpawnDirect": 0, "ScaleSpawnCount": 0}
CHANNEL_WRITE_FUNCTIONS = {"Num": 0, "Write": 0, "Append": 0}
CHANNEL_FUNCTIONS = {"NiagaraDataInterfaceDataChannelRead": CHANNEL_READ_FUNCTIONS,
                     "NiagaraDataInterfaceDataChannelWrite": CHANNEL_WRITE_FUNCTIONS}
# specifier VarType(UE FNiagaraTypeDefinition ImportText)의 ClassStructOrEnum 이름 → Plume 타입 이름(12.15.13).
# UE 채널 float 변수는 double 타입이다(RC:1342).
CHANNEL_VAR_TYPES = {"NiagaraInt32": "int", "NiagaraDouble": "float", "NiagaraFloat": "float", "Vector2D": "vec2",
                     "Vector2f": "vec2", "Vector": "vec3", "Vector3f": "vec3", "Vector4": "vec4", "Vector4f": "vec4",
                     "NiagaraPosition": "position", "NiagaraBool": "bool"}
# 글은 괄호 struct 꼴이고 경로는 따옴표("…") 또는 class 접두(ScriptStruct'…')로 싸일 수 있다.
CHANNEL_VAR_TYPE_PATTERN = re.compile(r'^\(\s*ClassStructOrEnum\s*=\s*([^,)]+?)\s*(?:,[^)]*)?\)$')
# 채널 DI 칸 → (Rocks 칸, 생략된 태그의 UE 기본값 — RH:81–136·WH:109–165).
CHANNEL_READ_FLAGS = {"bAutoLinkToSpawningNDC": ("autoLinkToSpawningChannel", True),
                      "bReadCurrentFrame": ("readCurrentFrame", False),
                      "bUpdateSourceDataEveryTick": ("updateSourceDataEveryTick", True),
                      "bOverrideSpawnGroupToDataChannelIndex": ("overrideSpawnGroupToChannelIndex", False),
                      "bOnlySpawnOnceOnSubticks": ("onlySpawnOnceOnSubticks", True)}
CHANNEL_WRITE_FLAGS = {"bPublishToGame": ("publishToGame", False), "bPublishToCPU": ("publishToCpu", False),
                       "bPublishToGPU": ("publishToGpu", False),
                       "bUpdateDestinationDataEveryTick": ("updateDestinationDataEveryTick", True),
                       "bOnlyWriteOnceOnSubticks": ("onlyWriteOnceOnSubticks", True)}
# UE ENiagaraDataChannelAllocationMode 글 → Rocks PlumeChannelAllocationMode 열거자(같은 이름).
UE_CHANNEL_ALLOCATION_MODES = {f"ENiagaraDataChannelAllocationMode::{mode}": mode for mode in ("Static", "Dynamic")}
# 채널 DI의 UE 컴파일 파생 자료 칸이다(옮기지 않는다 — 쿠킹이 다시 만든다).
CHANNEL_IGNORED_FIELDS = ("CompiledData",)
# UE FNiagaraCustomVersion(NiagaraCustomVersion.cpp 6)과 읽기 DI 옛 기본값 경계(NDCSpawnGroupOverrideDisabledByDefault
# — RC:638–649, PUD603).
NIAGARA_CUSTOM_VERSION_GUID = "FCF57AFA50764283B9A9E658FFA02D32"
NIAGARA_NDC_SPAWN_GROUP_OVERRIDE_DISABLED = 86
# MousePosition DI의 함수다(UE NiagaraDataInterfaceMousePosition.cpp — 함수 하나, 판 0, 9.23.4 PU8h2).
MOUSE_POSITION_FUNCTIONS = ("GetMousePosition",)
# UE NDICollisionQueryLocal의 GPU 함수다(PU9까지 Rocks 서술에 없다 — 9.22.7).
COLLISION_QUERY_GPU_FUNCTIONS = ("QuerySceneDepthGPU", "QueryScenePartialDepthGPU", "QueryCustomDepthGPU",
                                 "QueryMeshDistanceFieldGPU", "IssueAsyncRayTraceGpu", "CreateAsyncRayTraceGpu",
                                 "ReserveAsyncRayTraceGpu", "ReadAsyncRayTraceGpu")
# 판 4(UE FNiagaraCollisionDIFunctionVersion) 전에 vec3였던 위치 핀이다(9.22.2 — 지금은 position).
COLLISION_QUERY_POSITION_VERSION = 4
COLLISION_QUERY_POSITION_PINS = (("in", "TraceStartWorld"), ("in", "TraceEndWorld"), ("out", "CollisionPosWorld"))
# UE ENDISkeletalMesh_SourceMode 글 → Rocks PlumeSkeletalMeshSourceMode 열거자(같은 이름 — 9.21.11 PU8g4e).
UE_SKELETAL_MESH_SOURCE_MODES = {f"ENDISkeletalMesh_SourceMode::{mode}": mode
                                 for mode in ("Default", "Source", "AttachParent", "DefaultMeshOnly", "ChildrenOnly")}
# UE ENDISkeletalMesh_SkinningMode 글 → Rocks PlumeSkeletalMeshSkinningMode 열거자(같은 이름). Invalid는 UE 편집기가
# 고를 수 없는 숨은 값이라 대응이 없다(ConvertError — PUD369).
UE_SKELETAL_MESH_SKINNING_MODES = {f"ENDISkeletalMesh_SkinningMode::{mode}": mode
                                   for mode in ("None", "SkinOnTheFly", "PreSkin")}
# UE OptionalComponentClass(TSubclassOf<USkinnedMeshComponent>) class 경로 → Rocks class 도구 이름(ClassRef 글).
UE_SKINNED_COMPONENT_CLASSES = {"/Script/Engine.SkeletalMeshComponent": "SkeletalMeshComponent",
                                "/Script/Engine.PoseableMeshComponent": "PoseableMeshComponent",
                                "/Script/Engine.SkinnedMeshComponent": "SkinnedMeshComponent"}
# SkeletalMesh DI 값 칸 → (Rocks 칸, 생략된 태그의 UE 기본값 — UNiagaraDataInterfaceSkeletalMesh 생성자·칸 초기값).
SKELETAL_MESH_PORT_FLAGS = {"bExcludeBone": ("excludeBone", False),
                            "bRequireCurrentFrameData": ("requireCurrentFrameData", True),
                            "bReadDeformedGeometry": ("readDeformedGeometry", True)}
SKELETAL_MESH_PORT_INTS = {"WholeMeshLOD": ("wholeMeshLod", -1), "UvSetIndex": ("uvSetIndex", 0)}
# 이름 목록 칸 → Rocks 칸(UE NAME_None은 빈 이름).
SKELETAL_MESH_PORT_NAME_LISTS = {"ComponentTags": "componentTags", "SamplingRegions": "samplingRegions",
                                 "FilteredBones": "filteredBones", "FilteredSockets": "filteredSockets"}
# UE 생성자 ExcludeBoneName "root" — 기본값과 같으면 저장하지 않는 칸이라 태그가 없으면 이 이름이다(PUD381).
SKELETAL_MESH_EXCLUDE_BONE_DEFAULT = "root"
# 판 올리기 이름 표(UE UpgradeFunctionCall 3377–3591 — SkeletalMeshPortDesc.cpp 미러): 판 < 1 표, 판 < 2·< 3 한 이름.
SKELETAL_MESH_V0_RENAMES = {
    "RandomSpecificBone": "RandomFilteredBone", "GetSpecificBoneCount": "GetFilteredBoneCount",
    "GetSpecificBone": "GetFilteredBone", "RandomSpecificSocketBone": "RandomFilteredSocket",
    "GetSpecificSocketCount": "GetFilteredSocketCount", "GetSpecificSocketTransform": "GetFilteredSocketTransform",
    "GetSpecificSocketBone": "GetFilteredSocket", "RandomFilteredSocketBone": "RandomFilteredSocket",
}
SKELETAL_MESH_V1_RENAMES = {"RandomVertex": "RandomFilteredVertex"}
SKELETAL_MESH_V2_RENAMES = {"GetFilteredSocketBone": "GetFilteredSocket"}
# UE ValidateFunction이 검증 오류를 내는 옛 이름 여섯(cpp 3073–3078 — 결합도 서술도 없다, PUD370).
SKELETAL_MESH_DEPRECATED_FUNCTIONS = (
    "GetTriPosition", "GetTriPositionWS", "GetTriPositionVelocityAndNormal", "GetTriPositionVelocityAndNormalWS",
    "GetTriPositionVelocityAndNormalBinormalTangent", "GetTriPositionVelocityAndNormalBinormalTangentWS")
# 판 올리기 뒤 이름으로 본 PUD368 함수(결과가 UE와 일부러 다를 수 있는 함수 — 9.21.11절 목록). 포트 단위 차이(가상 뼈
# 기준 pose·무게 0 영향·None 모드 소켓 소스 등)와 방어 값만 바꾼 함수는 함수 목록으로 알리지 않는다.
SKELETAL_MESH_PUD368_FUNCTIONS = frozenset((
    "GetSkinnedBoneData", "GetSkinnedBoneDataWS", "GetSkinnedBoneDataInterpolated",
    "GetSkinnedBoneDataWSInterpolated", "RandomBone", "GetUnfilteredBoneCount", "GetUnfilteredBone",
    "RandomUnfilteredBone", "GetFilteredSocket", "RandomFilteredSocket", "RandomFilteredSocketOrBone",
    "GetFilteredSocketOrBoneCount", "GetFilteredSocketOrBone", "GetFilteredSocketTransform", "RandomTriCoord",
    "RandomFilteredTriangle", "IsValidTriCoord", "GetFilteredTriangle", "GetTriangleData", "GetSkinnedTriangleData",
    "GetSkinnedTriangleDataWS", "GetSkinnedTriangleDataInterpolated", "GetSkinnedTriangleDataWSInterpolated",
    "GetSkinnedTriangleVertexData", "GetSkinnedTriangleVertexDataWS", "GetSkinnedTriangleVertexDataInterpolated",
    "GetSkinnedTriangleVertexDataWSInterpolated", "GetSkinnedVertexData", "GetSkinnedVertexDataWS",
    "GetSkinnedVertexDataInterpolated", "GetSkinnedVertexDataInterpolatedWS", "IsValidVertex",
    "IsValidFilteredVertex", "GetVertexColor", "GetVertexUV",
))
# 벡터 원소 꼴 → 리플렉션 JSON 성분 이름(CoreTypeBindings Vec2·Vec3·Vec4·Quat·LinearColor 미러).
ARRAY_COMPONENTS = {"vec2": ("x", "y"), "vec3": ("x", "y", "z"), "position": ("x", "y", "z"),
                    "vec4": ("x", "y", "z", "w"), "quat": ("x", "y", "z", "w"), "color": ("r", "g", "b", "a")}
INT32_MIN = -(1 << 31)
INT32_LIMIT = 1 << 31
UINT8_LIMIT = 256
MATRIX_VALUES = 16
PORT_CLASSES = CURVE_PORT_CLASSES | set(DATA_PORTS.values())
# UE ENiagaraDataInterfaceEmitterBindingMode 글 → Rocks PlumeEmitterBindingMode 열거자.
UE_EMITTER_BINDING_MODES = {"ENiagaraDataInterfaceEmitterBindingMode::Self": "Self",
                            "ENiagaraDataInterfaceEmitterBindingMode::Other": "Other"}
UINT32_LIMIT = 1 << 32
# 커브 DI 공통 칸: UE 칸 → (Rocks 칸, 생략된 태그의 UE 기본값 — UNiagaraDataInterfaceCurveBase 생성자).
CURVE_PORT_FIELDS = {
    "bUseLUT": ("useLut", True), "bOptimizeLUT": ("optimizeLut", True),
    "bOverrideOptimizeThreshold": ("overrideOptimizeThreshold", False),
    "OptimizeThreshold": ("optimizeThreshold", 0.01), "bExposeCurve": ("exposeCurve", False),
}
# 저장 LUT 칸(UE 저장 LUT 기록 --ue-luts — 생략된 태그는 CDO 값: SetDefaultLUT·생성자).
CURVE_LUT_FIELDS = {"LUTMinTime": 0.0, "LUTMaxTime": 1.0, "LUTInvTimeRange": 1.0, "LUTNumSamplesMinusOne": 0.0}
# 옮기지 않는 칸: MergeId(에디터 병합 식별), ExposedTexture(bExposeCurve에서 다시 만드는 유도 데이터 — PU9).
CURVE_IGNORED_FIELDS = ("MergeId", "ExposedTexture")
# 모든 DI 기반(UNiagaraMergeable)의 편집 전용 칸이다(데이터 포트는 convert_data_port 입구에서 버린다).
DI_MERGE_ID_FIELD = "MergeId"
# UE FRealCurve 기본 DefaultValue(MAX_flt — 기본값 없음)의 float bit다.
UE_MAX_FLT_BITS = 0x7F7FFFFF
# UE 키 enum 번호 → Rocks 열거자(번호가 같다 — CurveTypes.h). 빠진 번호는 아래 규칙.
UE_CURVE_INTERP = {0: "Linear", 1: "Constant", 2: "Cubic"}  # 3 RCIM_None(Hidden)은 ConvertError
UE_CURVE_TANGENT = {0: "Auto", 1: "User", 2: "Break"}  # 3 RCTM_None(Hidden)은 ConvertError
UE_CURVE_TANGENT_SMART_AUTO = 4  # RCTM_SmartAuto → User + 경고(평가는 저장된 접선이라 같다)
UE_CURVE_WEIGHT = {0: "None", 1: "Arrive", 2: "Leave", 3: "Both"}
UE_CURVE_EXTRAPOLATION = {"RCCE_Cycle": "Cycle", "RCCE_CycleWithOffset": "CycleWithOffset",
                          "RCCE_Oscillate": "Oscillate", "RCCE_Linear": "Linear", "RCCE_Constant": "Constant",
                          "RCCE_None": "Cycle"}  # RCCE_None은 동작이 Cycle(CurveData 2절)
ROCKS_ENUM_SOURCES = ("Runtime/Plume/Private/PlumeLibraryEnums.cpp", "Runtime/Plume/Private/PlumeEngineConstants.cpp")
# 엔진 모듈 포트가 RegisterEnum으로 올리는 enum: Rocks enum 이름 → (소스, 값 배열 이름)(09.18.9 PU8g1).
ROCKS_MODULE_ENUM_TABLES = {
    "PlumeSplitScreenType": ("Runtime/EnginePlume/Private/EnginePlumePorts.cpp", "CameraSplitScreenValues"),
    "PlumeCollisionChannel": ("Runtime/EnginePlume/Private/CollisionQueryPortDesc.cpp", "CollisionChannelValues"),
    "PlumeChannelSpawnMode": ("Runtime/EnginePlume/Private/EnginePlumePorts.cpp", "ChannelSpawnModeValues"),
    "PlumeChannelSpawnScaleMode": ("Runtime/EnginePlume/Private/EnginePlumePorts.cpp", "ChannelSpawnScaleModeValues"),
    "PlumeConditionalOperator": ("Runtime/EnginePlume/Private/EnginePlumePorts.cpp", "ConditionalOperatorValues"),
}
# Camera DI 칸 → (Rocks 칸, 생략된 태그의 UE 기본값 — UNiagaraDataInterfaceCamera 칸 초기값, 09.18.9 PU8g1).
CAMERA_PORT_FIELDS = {"PlayerControllerIndex": ("playerControllerIndex", 0),
                      "bRequireCurrentFrameData": ("requireCurrentFrameData", True)}
# DebugDraw DI 칸 → (Rocks 칸, 생략된 태그의 UE 기본값 — UNiagaraDataInterfaceDebugDraw 칸 초기값, 09.19.10 PU8g2).
DEBUG_DRAW_PORT_FIELDS = {"OverrideMaxLineInstances": ("overrideMaxLineInstances", 0)}
# 번역이 더하는 specifier다(UE FNiagaraHlslTranslator — 저장하지 않는다, 09.19.10 PU8g2). 저장된 값은 옮기지 않는다.
TRANSLATOR_SPECIFIERS = ("CompilerTagKey",)
# UE 구조체 → Rocks 엔진 구조체(06.12.23 PU4f5a — RegisterPlumeEngineTypes)와 값 byte 수.
# MeshTriCoordinate는 메시 포트 삼각형 좌표다(09.20.8 PU8g3a — UE C++ 생성자 값 Tri −1은 옮기지 않는다).
# NiagaraEmitterID는 채널 생성 함수의 이미터 입력이다(12.15.13 PU11c1c — UE 기본값 ID −1은 옮기지 않는다).
UE_STRUCTS = {"NiagaraSpawnInfo": "PlumeSpawnInfo", "NiagaraRandInfo": "PlumeRandInfo",
              "MeshTriCoordinate": "PlumeMeshTriCoordinate", "NiagaraEmitterID": "PlumeEmitterId"}
STRUCT_BYTES = {"PlumeSpawnInfo": 16, "PlumeRandInfo": 12, "PlumeMeshTriCoordinate": 16, "PlumeEmitterId": 4}
# int32 성분이 여럿인 기본 타입의 성분 수(PlumeTypeRegistry — id는 index·acquireTag). 없는 타입은 성분 하나다.
INT_WIDTH = {"id": 2}
FLOAT_WIDTH = {"float": 1, "vec2": 2, "vec3": 3, "vec4": 4, "color": 4, "quat": 4, "position": 3, "matrix": 16}
# static 타입 핀 category다(UEdGraphSchema_Niagara PinCategoryStaticType·PinCategoryStaticEnum — 06.12.20 PUD117).
STATIC_PIN_CATEGORIES = ("StaticType", "StaticEnum")
# UE FNiagaraCompileEventSeverity 항목 이름 = Rocks PlumeCompileSeverity 이름(Log·Display·Warning·Error).
COMPILE_SEVERITIES = ("Log", "Display", "Warning", "Error")
INPUT_USAGE = {"Parameter": "Parameter", "SystemConstant": "SystemConstant",
               "TranslatorConstant": "TranslatorConstant", "Attribute": "Attribute"}


class ConvertError(Exception):
    pass


def b64(raw):
    return base64.b64encode(raw).decode("ascii")


def ref_name(ref):
    return ref.rsplit(".", 1)[-1] if ref else ""


def rocks_type(ref):
    name = ref_name(ref)
    if name in UE_TYPES:
        return UE_TYPES[name]
    if name in UE_ENUMS:
        return UE_ENUMS[name]
    if name in UE_STRUCTS:
        return UE_STRUCTS[name]
    if name in CURVE_PORTS:
        return CURVE_PORTS[name][0]
    if name in DATA_PORTS:
        return DATA_PORTS[name]
    if name in BLOCKED_PORTS:
        # 포트가 아직 없는 데이터 인터페이스는 그 포트 단계까지 dataPort다(막힌 포트 마커 — PUD112).
        return "dataPort"
    if name.startswith(DATA_INTERFACE_PREFIX):
        raise ConvertError(f"UE data interface {name!r} has no Plume port and no BLOCKED_PORTS row")
    raise ConvertError(f"unknown UE type {ref!r}")


def pin_type(pin):
    obj = pin["type"].get("object") or ""
    if obj:
        return rocks_type(obj)
    raise ConvertError(f"pin {pin['name']!r} has no type object")


def zero_bytes(type_name):
    if type_name in STRUCT_BYTES:
        return b"\0" * STRUCT_BYTES[type_name]
    if type_name in INT_WIDTH:
        return b"\0" * (4 * INT_WIDTH[type_name])
    if type_name in FLOAT_WIDTH:
        return b"\0" * (4 * FLOAT_WIDTH[type_name])
    return b"\0" * 4


def curve_float(value, where):
    """UE float 칸 값 → 리플렉션 JSON 값. 유한 값은 float32 값을 double로 넓힌 정확한 글이다(double로 읽어
    float로 줄여도, float로 바로 읽어도 같은 bit — 이중 반올림이 없다). ±Inf는 글이다. NaN은 payload bit를
    JSON에 담을 수 없어 ConvertError다(값을 바꿔 옮기지 않는다)."""
    if not isinstance(value, (int, float)) or isinstance(value, bool):
        raise ConvertError(f"{where}: {value!r} is not a float")
    if value != value:
        raise ConvertError(f"{where}: NaN cannot be carried")
    if value in (float("inf"), float("-inf")):
        return "inf" if value > 0 else "-inf"
    return struct.unpack("<f", struct.pack("<f", value))[0]


def f32_bits(value):
    return struct.unpack("<I", struct.pack("<f", value))[0]


def convert_rich_curve(curve, where, warnings):
    """UE FRichCurve(태그 속성 struct — uasset_reader) → Rocks TangentCurve 리플렉션 JSON(09.11.9)."""
    if not isinstance(curve, dict) or curve.get("_struct") != "RichCurve":
        raise ConvertError(f"{where}: not a RichCurve")
    unknown = set(curve) - {"_struct", "Keys", "DefaultValue", "PreInfinityExtrap", "PostInfinityExtrap"}
    if unknown:
        raise ConvertError(f"{where}: unknown RichCurve fields {sorted(unknown)}")
    keys = []
    for index, key in enumerate(curve.get("Keys", [])):
        at = f"{where}.Keys[{index}]"
        if not isinstance(key, dict) or "interpMode" not in key:
            raise ConvertError(f"{at}: key was not read")
        if key["interpMode"] not in UE_CURVE_INTERP:
            raise ConvertError(f"{at}: interp mode {key['interpMode']} has no Rocks value")
        tangent = key["tangentMode"]
        if tangent == UE_CURVE_TANGENT_SMART_AUTO:
            warnings.append(f"{at}: SmartAuto tangent mode becomes User (the stored tangents are kept)")
            tangent = 1
        if tangent not in UE_CURVE_TANGENT:
            raise ConvertError(f"{at}: tangent mode {tangent} has no Rocks value")
        if key["tangentWeightMode"] not in UE_CURVE_WEIGHT:
            raise ConvertError(f"{at}: tangent weight mode {key['tangentWeightMode']} has no Rocks value")
        keys.append({
            "time": curve_float(key["time"], at), "value": curve_float(key["value"], at),
            "interp": UE_CURVE_INTERP[key["interpMode"]], "tangentMode": UE_CURVE_TANGENT[tangent],
            "tangentWeight": UE_CURVE_WEIGHT[key["tangentWeightMode"]],
            "arriveTangent": curve_float(key["arriveTangent"], at),
            "arriveTangentWeight": curve_float(key["arriveTangentWeight"], at),
            "leaveTangent": curve_float(key["leaveTangent"], at),
            "leaveTangentWeight": curve_float(key["leaveTangentWeight"], at)})
    default = curve.get("DefaultValue")
    if default is not None and f32_bits(default) == UE_MAX_FLT_BITS:
        default = None
    result = {"keys": keys, "defaultValue": None if default is None else curve_float(default, where + ".DefaultValue")}
    for ue_field, field in (("PreInfinityExtrap", "preExtrapolation"), ("PostInfinityExtrap", "postExtrapolation")):
        value = str(curve.get(ue_field, "RCCE_Constant")).split("::")[-1]
        if value not in UE_CURVE_EXTRAPOLATION:
            raise ConvertError(f"{where}.{ue_field}: {value!r} has no Rocks value")
        result[field] = UE_CURVE_EXTRAPOLATION[value]
    return result


def convert_curve_port(di_class, props, where, warnings):
    """커브 DI 하위 객체 → (포트 class, 리플렉션 JSON 속성, UE 저장 LUT 기록)(09.11.9 PU8e2).
    생략된 태그는 UE 기본값이고, 기본값과 같은 칸도 낸다."""
    port, curves, exposed_default = CURVE_PORTS[di_class]
    known = {ue for ue, _ in curves} | set(CURVE_PORT_FIELDS) | set(CURVE_LUT_FIELDS) | set(CURVE_IGNORED_FIELDS)
    known |= {"ExposedName", "ShaderLUT", "CurveAsset"}
    unknown = set(props) - known
    if unknown:
        raise ConvertError(f"{where}: unknown {di_class} fields {sorted(unknown)}")
    if (props.get("CurveAsset") or {}).get("ref"):
        # UE는 SyncCurvesToAsset로 에셋 키를 쓴다(DI 키가 오래됐을 수 있다). 커브 에셋 연결은 PU20이다.
        raise ConvertError(f"{where}: CurveAsset is set (curve asset links are PU20)")
    properties = {}
    for ue_field, (field, default) in CURVE_PORT_FIELDS.items():
        value = props.get(ue_field, default)
        properties[field] = curve_float(value, f"{where}.{ue_field}") if isinstance(default, float) else bool(value)
    exposed = props.get("ExposedName")
    properties["exposedName"] = exposed_default if exposed is None else str(exposed)
    for ue_field, field in curves:
        empty = {"_struct": "RichCurve"}
        properties[field] = convert_rich_curve(props.get(ue_field, empty), f"{where}.{ue_field}", warnings)
    lut_values = props.get("ShaderLUT")
    if lut_values is None:
        lut_values = [0.0] * len(curves)
    if not isinstance(lut_values, list):
        raise ConvertError(f"{where}.ShaderLUT: not a float array")
    lut = {"values": [f32_bits(value) for value in lut_values]}
    for ue_field, default in CURVE_LUT_FIELDS.items():
        lut[ue_field] = f32_bits(props.get(ue_field, default))
    return port, properties, lut


def int32_value(value, where):
    if not isinstance(value, int) or isinstance(value, bool) or not INT32_MIN <= value < INT32_LIMIT:
        raise ConvertError(f"{where}: {value!r} is not an int32")
    return value


def convert_array_element(kind, value, where):
    """배열 DI 원소 하나 → 리플렉션 JSON 값(09.13.8). float 성분은 curve_float 규칙(float32 반올림, NaN 거절)이다."""
    if kind == "float":
        return curve_float(value, where)
    if kind == "int32":
        return int32_value(value, where)
    if kind == "uint8":
        value = int32_value(value, where)
        if not 0 <= value < UINT8_LIMIT:
            # UE는 아래 8 bit로 자르지만(InternalIntData) 값을 바꿔 옮기지 않는다.
            raise ConvertError(f"{where}: {value!r} is not a uint8")
        return value
    if kind == "bool":
        if not isinstance(value, bool):
            raise ConvertError(f"{where}: {value!r} is not a bool")
        return value
    if kind == "id":
        if not isinstance(value, dict) or value.get("_struct") != "NiagaraID":
            raise ConvertError(f"{where}: not a NiagaraID")
        unknown = set(value) - {"_struct", "Index", "AcquireTag"}
        if unknown:
            raise ConvertError(f"{where}: unknown NiagaraID fields {sorted(unknown)}")
        # FNiagaraID 생략 태그는 UE 기본값(INDEX_NONE)이다.
        return {"index": int32_value(value.get("Index", -1), f"{where}.Index"),
                "acquireTag": int32_value(value.get("AcquireTag", -1), f"{where}.AcquireTag")}
    if kind == "matrix":
        if not isinstance(value, list) or len(value) != MATRIX_VALUES:
            raise ConvertError(f"{where}: not a 16 value matrix")
        return {"m": [curve_float(item, f"{where}[{index}]") for index, item in enumerate(value)]}
    names = ARRAY_COMPONENTS[kind]
    if kind == "position":
        # FNiagaraPosition은 FVector3f 파생 USTRUCT라 tagged X·Y·Z다(NATIVE_STRUCTS에 없다).
        if not isinstance(value, dict) or value.get("_struct") != "NiagaraPosition":
            raise ConvertError(f"{where}: not a NiagaraPosition")
        unknown = set(value) - {"_struct", "X", "Y", "Z"}
        if unknown:
            raise ConvertError(f"{where}: unknown NiagaraPosition fields {sorted(unknown)}")
        value = [value.get(axis, 0.0) for axis in ("X", "Y", "Z")]
    if not isinstance(value, list) or len(value) != len(names):
        raise ConvertError(f"{where}: not a {len(names)} component {kind}")
    return {name: curve_float(item, f"{where}.{name}") for name, item in zip(names, value)}


def convert_array_port(di_class, props, where):
    """배열 DI 하위 객체 → (포트 class, 리플렉션 JSON 속성)(09.13.8 PU8f2). 생략된 태그는 UE 기본값(MaxElements 0,
    GpuSyncMode SyncCpuToGpu, 빈 배열)이고 Internal* 칸은 읽지 않으며 모르는 칸은 ConvertError다."""
    port, field, kind = ARRAY_PORTS[di_class]
    unknown = set(props) - {"MaxElements", "GpuSyncMode", field} - set(ARRAY_IGNORED_FIELDS)
    if unknown:
        raise ConvertError(f"{where}: unknown {di_class} fields {sorted(unknown)}")
    max_elements = int32_value(props.get("MaxElements", 0), f"{where}.MaxElements")
    if max_elements < 0:
        raise ConvertError(f"{where}.MaxElements: {max_elements} is negative")
    mode = props.get("GpuSyncMode", "ENiagaraGpuSyncMode::SyncCpuToGpu")
    if mode not in UE_GPU_SYNC_MODES:
        raise ConvertError(f"{where}.GpuSyncMode: {mode!r} has no Rocks value")
    values = props.get(field, [])
    if not isinstance(values, list):
        raise ConvertError(f"{where}.{field}: not an array")
    return port, {"maxElements": max_elements, "gpuSyncMode": UE_GPU_SYNC_MODES[mode],
                  "values": [convert_array_element(kind, value, f"{where}.{field}[{index}]")
                             for index, value in enumerate(values)]}


def convert_data_port(di_class, props, where, warnings, niagara_version=None):
    """데이터만 쓰는 DI 하위 객체 → (포트 class, 리플렉션 JSON 속성)(09.12.6 PU8f1, 배열은 09.13.8 PU8f2,
    렌더러 정보는 09.14.11 PU8f3). 생략된 태그는 UE 기본값(Seed 0, BindingMode Other, EmitterName 빈 이름,
    빈 렌더러 참조)이고 모르는 칸과 렌더러 객체 경로는 ConvertError다. warnings는 StaticMesh 포트가 쓴다.
    niagara_version은 DI가 든 패키지의 Niagara custom version이다(채널 읽기 포트의 옛 기본값 — PUD603)."""
    # MergeId는 모든 DI의 기반 UNiagaraMergeable의 편집 전용 칸(에디터 병합 식별 — NiagaraMergeable.h)이라 옮기지
    # 않는다(커브 포트의 CURVE_IGNORED_FIELDS와 같다). SkeletalMesh 함수 원본의 DI 하위 객체가 저장한다.
    props = {field: value for field, value in props.items() if field != DI_MERGE_ID_FIELD}
    if di_class in ARRAY_PORTS:
        return convert_array_port(di_class, props, where)
    port = DATA_PORTS[di_class]
    if di_class == "NiagaraDataInterfaceExport":
        return port, convert_export_port(props, where)
    if di_class == "NiagaraDataInterfaceCurlNoise":
        unknown = set(props) - {"Seed"}
        if unknown:
            raise ConvertError(f"{where}: unknown {di_class} fields {sorted(unknown)}")
        seed = props.get("Seed", 0)
        if not isinstance(seed, int) or isinstance(seed, bool) or not 0 <= seed < UINT32_LIMIT:
            raise ConvertError(f"{where}.Seed: {seed!r} is not a uint32")
        return port, {"seed": seed}
    if di_class in RENDERER_INFO_FIELDS:
        field = RENDERER_INFO_FIELDS[di_class]
        unknown = set(props) - {field}
        if unknown:
            raise ConvertError(f"{where}: unknown {di_class} fields {sorted(unknown)}")
        renderer = props.get(field)
        if renderer is not None and (not isinstance(renderer, dict) or set(renderer) != {"ref"}):
            raise ConvertError(f"{where}.{field}: not an object reference")
        if renderer is not None and renderer["ref"]:
            # 렌더러 객체 대응은 시스템 변환(PU20)이 정한다. 경로를 조용히 버리지 않는다(PUD303).
            raise ConvertError(f"{where}.{field}: renderer {renderer['ref']!r} cannot be carried "
                               "(renderer references are converted with systems, PU20)")
        return port, {}
    if di_class == "NiagaraDataInterfaceCamera":
        return port, convert_camera_port(props, where)
    if di_class == "NiagaraDataInterfaceDebugDraw":
        return port, convert_debug_draw_port(props, where)
    if di_class == "NiagaraDataInterfaceCollisionQuery":
        # 칸이 없다(9.22.7 PU8g5c — UE UNiagaraDataInterfaceCollisionQuery의 저장 칸은 없다).
        if props:
            raise ConvertError(f"{where}: unknown {di_class} fields {sorted(props)}")
        return port, {}
    if di_class == "NiagaraDataInterfaceDataChannelRead":
        return port, convert_channel_read_port(props, where, niagara_version)
    if di_class == "NiagaraDataInterfaceDataChannelWrite":
        return port, convert_channel_write_port(props, where)
    if di_class == "NiagaraDataInterfaceMousePosition":
        # 칸이 없다(9.23.4 PU8h2 — UE UNiagaraDataInterfaceMousePosition의 저장 칸은 없다).
        if props:
            raise ConvertError(f"{where}: unknown {di_class} fields {sorted(props)}")
        return port, {}
    if di_class == "NiagaraDataInterfaceStaticMesh":
        return port, convert_static_mesh_port(props, where, warnings)
    if di_class == "NiagaraDataInterfaceSkeletalMesh":
        return port, convert_skeletal_mesh_port(props, where, warnings)
    if di_class == "NiagaraDataInterfaceParticleRead":
        # 옛 칸 EmitterName(FString)이 비지 않으면 UE PostLoad처럼 Other 결합으로 이긴다(09.16.9 PU8f5).
        unknown = set(props) - {"EmitterBinding", "EmitterName"}
        if unknown:
            raise ConvertError(f"{where}: unknown {di_class} fields {sorted(unknown)}")
        binding = convert_emitter_binding(props, where)
        legacy = props.get("EmitterName", "")
        if not isinstance(legacy, str):
            raise ConvertError(f"{where}.EmitterName: {legacy!r} is not a string")
        if legacy:
            binding = {"mode": "Other", "emitterName": legacy}
        return port, {"emitterBinding": binding}
    unknown = set(props) - {"EmitterBinding"}
    if unknown:
        raise ConvertError(f"{where}: unknown {di_class} fields {sorted(unknown)}")
    return port, {"emitterBinding": convert_emitter_binding(props, where)}


def channel_common_fields(di_class, props, where):
    """채널 DI 두 class가 같이 두는 칸(12.15.13 PU11c1c): 파생 칸 CompiledData는 버리고, Channel 참조 경로와 저장된
    AccessContext는 ConvertError다(PUD604). 남은 칸(bool·모드 칸)을 돌려준다."""
    props = {field: value for field, value in props.items() if field not in CHANNEL_IGNORED_FIELDS}
    if object_reference_set(props.pop("Channel", None), f"{where}.Channel"):
        raise ConvertError(f"{where}.Channel: data channel references cannot be carried "
                           "(channel assets are converted with systems, PU20)")
    if "AccessContext" in props:
        raise ConvertError(f"{where}.AccessContext: a stored {di_class} access context cannot be carried "
                           "(the Rocks context has no stored fields — PU11b2)")
    return props


def channel_flags(table, props, where, defaults=None):
    """bool 칸 테이블(UE 칸 → (Rocks 칸, 기본값)) → Rocks 속성. defaults는 칸별 기본값 대체다(PUD603)."""
    properties = {}
    for ue_field, (field, default) in table.items():
        value = props.get(ue_field, (defaults or {}).get(ue_field, default))
        if not isinstance(value, bool):
            raise ConvertError(f"{where}.{ue_field}: {value!r} is not a bool")
        properties[field] = value
    return properties


def convert_channel_read_port(props, where, niagara_version):
    """DataChannelRead DI 칸 → ChannelReadPort 속성(12.15.13 PU11c1c). 생략된 태그는 UE 기본값이고, 패키지 Niagara 판이
    86 전이면 생략된 spawn group 칸은 참이다(UE Serialize — PUD603). 그때 판을 모르면 ConvertError다."""
    props = channel_common_fields("NiagaraDataInterfaceDataChannelRead", props, where)
    unknown = set(props) - set(CHANNEL_READ_FLAGS)
    if unknown:
        raise ConvertError(f"{where}: unknown NiagaraDataInterfaceDataChannelRead fields {sorted(unknown)}")
    defaults = {}
    if "bOverrideSpawnGroupToDataChannelIndex" not in props:
        if niagara_version is None:
            raise ConvertError(f"{where}.bOverrideSpawnGroupToDataChannelIndex: the default depends on the package "
                               "Niagara version, which is not known")
        if not isinstance(niagara_version, int) or isinstance(niagara_version, bool):
            raise ConvertError(f"{where}: Niagara version {niagara_version!r} is not an int")
        if niagara_version < NIAGARA_NDC_SPAWN_GROUP_OVERRIDE_DISABLED:
            defaults["bOverrideSpawnGroupToDataChannelIndex"] = True
    return channel_flags(CHANNEL_READ_FLAGS, props, where, defaults)


def convert_channel_write_port(props, where):
    """DataChannelWrite DI 칸 → ChannelWritePort 속성(12.15.13 PU11c1c). 생략된 태그는 UE 기본값(Static, 0, 거짓 셋,
    참 둘)이다. 모르는 모드·uint32 아닌 할당 수·모르는 칸은 ConvertError다."""
    props = channel_common_fields("NiagaraDataInterfaceDataChannelWrite", props, where)
    unknown = set(props) - set(CHANNEL_WRITE_FLAGS) - {"AllocationMode", "AllocationCount"}
    if unknown:
        raise ConvertError(f"{where}: unknown NiagaraDataInterfaceDataChannelWrite fields {sorted(unknown)}")
    mode = props.get("AllocationMode", "ENiagaraDataChannelAllocationMode::Static")
    if mode not in UE_CHANNEL_ALLOCATION_MODES:
        raise ConvertError(f"{where}.AllocationMode: {mode!r} has no Rocks value")
    count = props.get("AllocationCount", 0)
    if not isinstance(count, int) or isinstance(count, bool) or not 0 <= count < UINT32_LIMIT:
        raise ConvertError(f"{where}.AllocationCount: {count!r} is not a uint32")
    properties = {"allocationMode": UE_CHANNEL_ALLOCATION_MODES[mode], "allocationCount": count}
    properties.update(channel_flags(CHANNEL_WRITE_FLAGS, props, where))
    return properties


def channel_var_type(value, where):
    """specifier VarType 글(UE FNiagaraTypeDefinition ImportText) → Plume 타입 이름(12.15.13). 다른 꼴·타입은
    ConvertError다."""
    match = CHANNEL_VAR_TYPE_PATTERN.match(value.strip())
    if not match:
        raise ConvertError(f"{where}: VarType {value!r} is not a Niagara type definition")
    path = match.group(1).strip()
    if len(path) >= 2 and path[0] == '"' and path[-1] == '"':
        path = path[1:-1]
    if "'" in path:
        # class 접두 꼴(ScriptStruct'/Script/Niagara.NiagaraInt32')이다.
        if path.count("'") != 2 or not path.endswith("'"):
            raise ConvertError(f"{where}: VarType {value!r} is not a Niagara type definition")
        path = path[path.index("'") + 1:-1]
    name = ref_name(path)
    if not path.startswith("/Script/") or name not in CHANNEL_VAR_TYPES:
        raise ConvertError(f"{where}: VarType {path!r} is not a data channel variable type")
    return CHANNEL_VAR_TYPES[name]


def convert_camera_port(props, where):
    """Camera DI 칸 → CameraPort 속성(09.18.9 PU8g1). 생략된 태그는 UE 기본값(0, 참)이다. 번호는 int32, 이번 프레임
    칸은 bool이 아니면 ConvertError고, 모르는 칸도 ConvertError다."""
    unknown = set(props) - set(CAMERA_PORT_FIELDS)
    if unknown:
        raise ConvertError(f"{where}: unknown NiagaraDataInterfaceCamera fields {sorted(unknown)}")
    index = props.get("PlayerControllerIndex", CAMERA_PORT_FIELDS["PlayerControllerIndex"][1])
    if not isinstance(index, int) or isinstance(index, bool) or not INT32_MIN <= index < INT32_LIMIT:
        raise ConvertError(f"{where}.PlayerControllerIndex: {index!r} is not an int32")
    current = props.get("bRequireCurrentFrameData", CAMERA_PORT_FIELDS["bRequireCurrentFrameData"][1])
    if not isinstance(current, bool):
        raise ConvertError(f"{where}.bRequireCurrentFrameData: {current!r} is not a bool")
    return {CAMERA_PORT_FIELDS["PlayerControllerIndex"][0]: index,
            CAMERA_PORT_FIELDS["bRequireCurrentFrameData"][0]: current}


def convert_debug_draw_port(props, where):
    """DebugDraw DI 칸 → DebugDrawPort 속성(09.19.10 PU8g2). 생략된 태그는 UE 기본값 0(모듈 설정값을 쓴다)이다.
    uint32가 아닌 값과 모르는 칸은 ConvertError다."""
    unknown = set(props) - set(DEBUG_DRAW_PORT_FIELDS)
    if unknown:
        raise ConvertError(f"{where}: unknown NiagaraDataInterfaceDebugDraw fields {sorted(unknown)}")
    field, default = DEBUG_DRAW_PORT_FIELDS["OverrideMaxLineInstances"]
    count = props.get("OverrideMaxLineInstances", default)
    if not isinstance(count, int) or isinstance(count, bool) or not 0 <= count < UINT32_LIMIT:
        raise ConvertError(f"{where}.OverrideMaxLineInstances: {count!r} is not a uint32")
    return {field: count}


def convert_static_mesh_port(props, where, warnings):
    """StaticMesh DI 칸 → StaticMeshPort 속성(9.20.12 PU8g3d). 생략된 태그는 UE 기본값(Default, 참·거짓·거짓,
    LOD 0, instance −1, 빈 목록·binding)이다. 메시 참조 경로는 ConvertError(PUD360 — 에셋 대응은 시스템 변환 PU20),
    레벨 Actor 참조는 Warning 뒤 비운다. 모르는 칸은 ConvertError다."""
    known = {"SourceMode", "SectionFilter", "LODIndexUserParameter", "MeshParameterBinding", "FilteredSockets"}
    known |= set(STATIC_MESH_PORT_FLAGS) | set(STATIC_MESH_PORT_INTS) | set(STATIC_MESH_PORT_MESHES)
    known |= set(STATIC_MESH_PORT_ACTORS) | set(STATIC_MESH_PORT_IGNORED)
    unknown = set(props) - known
    if unknown:
        raise ConvertError(f"{where}: unknown NiagaraDataInterfaceStaticMesh fields {sorted(unknown)}")
    for field in STATIC_MESH_PORT_MESHES:
        if object_reference_set(props.get(field), f"{where}.{field}"):
            raise ConvertError(f"{where}.{field}: mesh {props[field]!r} cannot be carried "
                               "(mesh references are converted with systems, PU20)")
    for field in STATIC_MESH_PORT_ACTORS:
        if object_reference_set(props.get(field), f"{where}.{field}"):
            warnings.append(f"{where}.{field}: {props[field]!r} is a level reference and is not converted")
    mode = props.get("SourceMode", "ENDIStaticMesh_SourceMode::Default")
    if mode not in UE_STATIC_MESH_SOURCE_MODES:
        raise ConvertError(f"{where}.SourceMode: {mode!r} has no Rocks value")
    properties = {"sourceMode": UE_STATIC_MESH_SOURCE_MODES[mode]}
    section_filter = props.get("SectionFilter", {"_struct": "NDIStaticMeshSectionFilter"})
    if not isinstance(section_filter, dict) or section_filter.get("_struct") != "NDIStaticMeshSectionFilter" or \
            set(section_filter) - {"_struct", "AllowedMaterialSlots"}:
        raise ConvertError(f"{where}.SectionFilter: not a NDIStaticMeshSectionFilter")
    slots = section_filter.get("AllowedMaterialSlots", [])
    if not isinstance(slots, list):
        raise ConvertError(f"{where}.SectionFilter.AllowedMaterialSlots: not an array")
    properties["sectionFilter"] = {"allowedMaterialSlots": [
        int32_value(slot, f"{where}.SectionFilter.AllowedMaterialSlots[{index}]") for index, slot in enumerate(slots)]}
    for ue_field, (field, default) in STATIC_MESH_PORT_FLAGS.items():
        value = props.get(ue_field, default)
        if not isinstance(value, bool):
            raise ConvertError(f"{where}.{ue_field}: {value!r} is not a bool")
        properties[field] = value
    for ue_field, (field, default) in STATIC_MESH_PORT_INTS.items():
        properties[field] = int32_value(props.get(ue_field, default), f"{where}.{ue_field}")
    # UE 생성자가 LOD binding은 int, 메시 binding은 UObject로 정한다. 메시 binding은 편집기가 고른 User 매개변수의
    # 타입(Actor·컴포넌트·메시 class — AdditionalAllowedClasses)을 따라가므로 타입을 보지 않는다. Rocks binding은
    # 이름만 두고 실행 때 이름으로 푼다(9.10절).
    properties["lodIndexUserParameter"] = {
        "name": user_parameter_name(props.get("LODIndexUserParameter"), f"{where}.LODIndexUserParameter",
                                    UE_INT_TYPE)}
    properties["meshParameterBinding"] = {
        "name": user_parameter_name(props.get("MeshParameterBinding"), f"{where}.MeshParameterBinding", None)}
    sockets = props.get("FilteredSockets", [])
    if not isinstance(sockets, list) or not all(isinstance(socket, str) for socket in sockets):
        raise ConvertError(f"{where}.FilteredSockets: not an array of names")
    # UE NAME_None은 빈 이름이다(convert_emitter_binding과 같다).
    properties["filteredSockets"] = ["" if socket == "None" else socket for socket in sockets]
    return properties


def convert_skeletal_mesh_port(props, where, warnings):
    """SkeletalMesh DI 칸 → SkeletalMeshPort 속성(9.21.11 PU8g4e). 생략된 태그는 UE 기본값(Default, SkinOnTheFly,
    빈 목록·binding, LOD −1, 제외 뼈 "root"·꺼짐, UV 셋 0, 참·참)이다. 메시 참조 경로는 ConvertError(PUD360), 레벨
    Actor 참조는 Warning 뒤 비운다. 빈 OptionalComponentClass는 칸을 내지 않는다(빈 ClassRef — UE처럼
    SkeletalMeshComponent를 찾는다). 모르는 칸·값은 ConvertError다."""
    known = {"SourceMode", "SkinningMode", "OptionalComponentClass", "MeshUserParameter", "ExcludeBoneName"}
    known |= set(SKELETAL_MESH_PORT_FLAGS) | set(SKELETAL_MESH_PORT_INTS) | set(SKELETAL_MESH_PORT_NAME_LISTS)
    known |= set(STATIC_MESH_PORT_MESHES) | set(STATIC_MESH_PORT_ACTORS) | set(STATIC_MESH_PORT_IGNORED)
    unknown = set(props) - known
    if unknown:
        raise ConvertError(f"{where}: unknown NiagaraDataInterfaceSkeletalMesh fields {sorted(unknown)}")
    for field in STATIC_MESH_PORT_MESHES:
        if object_reference_set(props.get(field), f"{where}.{field}"):
            raise ConvertError(f"{where}.{field}: mesh {props[field]!r} cannot be carried "
                               "(mesh references are converted with systems, PU20)")
    for field in STATIC_MESH_PORT_ACTORS:
        if object_reference_set(props.get(field), f"{where}.{field}"):
            warnings.append(f"{where}.{field}: {props[field]!r} is a level reference and is not converted")
    mode = props.get("SourceMode", "ENDISkeletalMesh_SourceMode::Default")
    if mode not in UE_SKELETAL_MESH_SOURCE_MODES:
        raise ConvertError(f"{where}.SourceMode: {mode!r} has no Rocks value")
    skinning = props.get("SkinningMode", "ENDISkeletalMesh_SkinningMode::SkinOnTheFly")
    if skinning not in UE_SKELETAL_MESH_SKINNING_MODES:
        raise ConvertError(f"{where}.SkinningMode: {skinning!r} has no Rocks value")
    exclude = props.get("ExcludeBoneName", SKELETAL_MESH_EXCLUDE_BONE_DEFAULT)
    if not isinstance(exclude, str):
        raise ConvertError(f"{where}.ExcludeBoneName: {exclude!r} is not a name")
    names = {}
    for ue_field, field in SKELETAL_MESH_PORT_NAME_LISTS.items():
        values = props.get(ue_field, [])
        if not isinstance(values, list) or not all(isinstance(name, str) for name in values):
            raise ConvertError(f"{where}.{ue_field}: not an array of names")
        names[field] = ["" if name == "None" else name for name in values]
    flags = {}
    for ue_field, (field, default) in SKELETAL_MESH_PORT_FLAGS.items():
        value = props.get(ue_field, default)
        if not isinstance(value, bool):
            raise ConvertError(f"{where}.{ue_field}: {value!r} is not a bool")
        flags[field] = value
    ints = {field: int32_value(props.get(ue_field, default), f"{where}.{ue_field}")
            for ue_field, (field, default) in SKELETAL_MESH_PORT_INTS.items()}
    # 칸 차례는 SkeletalMeshPort 선언 차례다(9.21.2절).
    properties = {"sourceMode": UE_SKELETAL_MESH_SOURCE_MODES[mode], "componentTags": names["componentTags"]}
    component_class = props.get("OptionalComponentClass")
    if object_reference_set(component_class, f"{where}.OptionalComponentClass"):
        path = component_class.get("ref") if isinstance(component_class, dict) else None
        if path not in UE_SKINNED_COMPONENT_CLASSES:
            raise ConvertError(f"{where}.OptionalComponentClass: {component_class!r} has no Rocks class")
        properties["optionalComponentClass"] = UE_SKINNED_COMPONENT_CLASSES[path]
    # UE 생성자가 binding 타입을 UObject로 정하고 편집기는 이름만 바꾼다(FNiagaraUserParameterBindingCustomization
    # OnActionSelected — 타입을 덮지 않는다). 고를 수 있는 매개변수도 같은 타입뿐이다.
    properties["meshUserParameter"] = {
        "name": user_parameter_name(props.get("MeshUserParameter"), f"{where}.MeshUserParameter", UE_OBJECT_TYPE)}
    properties["skinningMode"] = UE_SKELETAL_MESH_SKINNING_MODES[skinning]
    properties["samplingRegions"] = names["samplingRegions"]
    properties["wholeMeshLod"] = ints["wholeMeshLod"]
    properties["filteredBones"] = names["filteredBones"]
    properties["filteredSockets"] = names["filteredSockets"]
    properties["excludeBoneName"] = "" if exclude == "None" else exclude
    properties["excludeBone"] = flags["excludeBone"]
    properties["uvSetIndex"] = ints["uvSetIndex"]
    properties["requireCurrentFrameData"] = flags["requireCurrentFrameData"]
    properties["readDeformedGeometry"] = flags["readDeformedGeometry"]
    return properties


def object_reference_set(value, where):
    """객체 참조 칸 값이 무엇을 가리키는지(uasset_reader 꼴: 강한 참조 {"ref": 경로}, soft 참조 "패키지.에셋[:하위]"
    글 또는 soft 경로 목록 번호 {"softIndex": n}). 태그가 없거나 빈 경로면 거짓이다. 번호는 UE가 기본값(null)과 다른
    값만 저장하므로 늘 참이다. 다른 꼴은 ConvertError다."""
    if value is None:
        return False
    if isinstance(value, dict) and set(value) == {"ref"} and isinstance(value["ref"], str):
        return bool(value["ref"])
    if isinstance(value, dict) and set(value) == {"softIndex"}:
        return True
    if isinstance(value, str):
        return value not in ("", ".", "None.None")
    raise ConvertError(f"{where}: {value!r} is not an object reference")


def user_parameter_name(binding, where, expected_type):
    """FNiagaraUserParameterBinding 칸 → 매개변수 이름(UE NAME_None은 빈 이름). 칸이 없으면 빈 이름이다. 타입 칸이
    있고 expected_type이 주어졌는데 다르면 ConvertError다(None이면 타입을 보지 않는다)."""
    if binding is None:
        return ""
    if not isinstance(binding, dict) or binding.get("_struct", "NiagaraUserParameterBinding") != \
            "NiagaraUserParameterBinding" or set(binding) - {"_struct", "Parameter"}:
        raise ConvertError(f"{where}: not a NiagaraUserParameterBinding")
    parameter = binding.get("Parameter", {})
    if not isinstance(parameter, dict) or set(parameter) - {"_struct", "name", "Name", "type", "data"}:
        raise ConvertError(f"{where}.Parameter: not a parameter variable")
    name = parameter.get("name", parameter.get("Name", ""))
    if not isinstance(name, str):
        raise ConvertError(f"{where}: {name!r} is not a name")
    kind = parameter.get("type")
    if kind is not None and expected_type is not None:
        inner = kind.get("ClassStructOrEnum") if isinstance(kind, dict) else None
        ref = inner.get("ref") if isinstance(inner, dict) else None
        if ref != expected_type:
            raise ConvertError(f"{where}: type {ref!r} is not {UE_TYPE_LABELS[expected_type]}")
    return "" if name == "None" else name


def convert_emitter_binding(props, where):
    """DI 칸 EmitterBinding(FNiagaraDataInterfaceEmitterBinding) → Rocks PlumeEmitterBinding JSON(09.12.6 PU8f1).
    칸이 없으면 UE 기본값(Other, 빈 이름)이다."""
    binding = props.get("EmitterBinding", {"_struct": "NiagaraDataInterfaceEmitterBinding"})
    if not isinstance(binding, dict) or binding.get("_struct") != "NiagaraDataInterfaceEmitterBinding":
        raise ConvertError(f"{where}.EmitterBinding: not a NiagaraDataInterfaceEmitterBinding")
    unknown = set(binding) - {"_struct", "BindingMode", "EmitterName"}
    if unknown:
        raise ConvertError(f"{where}.EmitterBinding: unknown fields {sorted(unknown)}")
    mode = binding.get("BindingMode", "ENiagaraDataInterfaceEmitterBindingMode::Other")
    if mode not in UE_EMITTER_BINDING_MODES:
        raise ConvertError(f"{where}.EmitterBinding.BindingMode: {mode!r} has no Rocks value")
    name = binding.get("EmitterName", "")
    if not isinstance(name, str):
        raise ConvertError(f"{where}.EmitterBinding.EmitterName: {name!r} is not a name")
    # UE NAME_None은 빈 이름이다(IsNone — 풀이가 −1).
    name = "" if name == "None" else name
    return {"mode": UE_EMITTER_BINDING_MODES[mode], "emitterName": name}


def convert_function_specifiers(props, where, warnings):
    """포트 호출 노드 칸 FunctionSpecifiers(TMap<FName, FName> — [key, value] 쌍 목록) → 노드 specifiers
    ([{key, value}], 원본 차례 — 09.16.9 PU8f5). 칸이 없거나 빈 map이면 None이다(노드에 적지 않는다). FName
    None 값은 빈 글이다. 번역이 더하는 key(TRANSLATOR_SPECIFIERS — 09.19.10 PU8g2)는 옮기지 않고 warnings에
    경고를 더한다."""
    pairs = props.get("FunctionSpecifiers")
    if pairs is None:
        return None
    if not isinstance(pairs, list):
        raise ConvertError(f"{where}.FunctionSpecifiers: not a map")
    specifiers = []
    for pair in pairs:
        if not isinstance(pair, list) or len(pair) != 2:
            raise ConvertError(f"{where}.FunctionSpecifiers: {pair!r} is not a key and value pair")
        key, value = pair
        if not isinstance(key, str) or not isinstance(value, str):
            raise ConvertError(f"{where}.FunctionSpecifiers: {pair!r} is not a pair of names")
        if key in ("", "None"):
            raise ConvertError(f"{where}.FunctionSpecifiers: {pair!r} has no key")
        if key in TRANSLATOR_SPECIFIERS:
            warnings.append(f"{where}: stored specifier {key} is not carried (the compiler adds it)")
            continue
        specifiers.append({"key": key, "value": "" if value == "None" else value})
    return specifiers or None


def convert_export_port(props, where):
    """Export DI 하위 객체 칸 → 리플렉션 JSON 속성(09.15.10 PU8f4). 생략된 태그는 UE 기본값(빈 binding, FixedSize,
    64, 1.0)이다. binding의 타입 칸이 없으면 UObject로 보고(UE 생성자), 있는데 UObject가 아니면 ConvertError다."""
    unknown = set(props) - {"CallbackHandlerParameter", "GPUAllocationMode", "GPUAllocationFixedSize",
                            "GPUAllocationPerParticleSize"}
    if unknown:
        raise ConvertError(f"{where}: unknown NiagaraDataInterfaceExport fields {sorted(unknown)}")
    name = user_parameter_name(props.get("CallbackHandlerParameter"), f"{where}.CallbackHandlerParameter",
                               UE_OBJECT_TYPE)
    mode = props.get("GPUAllocationMode", "ENDIExport_GPUAllocationMode::FixedSize")
    if mode not in UE_EXPORT_GPU_MODES:
        raise ConvertError(f"{where}.GPUAllocationMode: {mode!r} has no Rocks value")
    fixed = int32_value(props.get("GPUAllocationFixedSize", 64), f"{where}.GPUAllocationFixedSize")
    per_particle = props.get("GPUAllocationPerParticleSize", 1.0)
    if not isinstance(per_particle, (int, float)) or isinstance(per_particle, bool) or \
            per_particle != per_particle or per_particle in (float("inf"), float("-inf")) or per_particle < 0:
        raise ConvertError(f"{where}.GPUAllocationPerParticleSize: {per_particle!r} is not a finite size")
    return {"callbackHandlerParameter": {"name": name}, "gpuAllocationMode": UE_EXPORT_GPU_MODES[mode],
            "gpuAllocationFixedSize": fixed,
            "gpuAllocationPerParticleSize": curve_float(per_particle, f"{where}.GPUAllocationPerParticleSize")}


def parse_int_default(text):
    """UE int pin default text → int, as FNiagaraEditorIntegerTypeUtilities::SetValueFromPinDefaultString reads it.

    LexTryParseString(int32) is Atoi (leading C whitespace, a sign, then ASCII digits up to the first other character,
    so "0.000000" and "3.5" read 0 and 3), and a 0 result counts only when a '0' comes before a '.' or a whitespace
    after the leading signs and whitespace. UE takes a failed text silently as 0 (the pin variable is unallocated) and
    an out-of-range text saturated (_wtoi); both stop the conversion here instead.
    """
    match = UE_INT_PREFIX.match(text)
    digits = match.group(2)
    value = int(match.group(1) + digits) if digits else 0
    if value == 0:
        rest = text.lstrip("+-" + UE_WHITESPACE)
        saw_zero = False
        for char in rest:
            if char in UE_WHITESPACE or char == ".":
                break
            saw_zero = saw_zero or char == "0"
            if not saw_zero:
                raise ConvertError(f"int default {text!r}")
        if not saw_zero:
            raise ConvertError(f"int default {text!r}")
    if not INT_MIN <= value <= INT_MAX:
        raise ConvertError(f"int default {text!r} out of range")
    return value


def parse_default(text, type_name, enum_value=None):
    """UE pin default text → value bytes (None for an empty text). enum_value: enum text → value."""
    if text == "":
        return None
    if type_name == "bool":
        if text.lower() not in ("true", "false"):
            raise ConvertError(f"bool default {text!r}")
        return struct.pack("<i", -1 if text.lower() == "true" else 0)
    if type_name == "int":
        return struct.pack("<i", parse_int_default(text))
    if type_name == "id":
        # UE FNiagaraEditorNiagaraIDTypeUtilities::SetValueFromPinDefaultString: "0"은 기본 ID(INDEX_NONE 둘 —
        # NiagaraConstants가 쓰는 옛 값), 아니면 ","로 나눈(빈 조각 버림) 두 int32(LexTryParseString)다. UE는
        # 실패하면 값을 두지 않는다(타입 0). 여기서는 멈춘다.
        if text == "0":
            return struct.pack("<2i", -1, -1)
        parts = [part for part in text.split(",") if part]
        if len(parts) != 2:
            raise ConvertError(f"default {text!r} for id")
        return struct.pack("<2i", parse_int_default(parts[0]), parse_int_default(parts[1]))
    if type_name in STRUCT_BYTES:
        # 구조체 핀 기본값 글은 그래프에 아직 없다(빈 글 = 타입 0). 나오면 꼴을 정할 때까지 멈춘다.
        raise ConvertError(f"struct default {text!r} for {type_name}")
    if type_name.startswith("Plume"):
        if enum_value is None:
            raise ConvertError(f"enum default {text!r} without its UE enum")
        return struct.pack("<i", enum_value(text))
    if type_name in FLOAT_WIDTH or type_name == "genericNumeric":
        if "=" in text:
            # FVector2f·FVector4f·FLinearColor 핀은 UE ExportText 꼴("X=1.000 Y=1.000", "(R=…,G=…)")이다.
            # 성분 이름은 그 타입 이름(XYZW 또는 RGBA)이 차례대로 모두 있어야 한다(06.12.19 PUD113).
            body = text.strip()
            if body.startswith("(") and body.endswith(")"):
                body = body[1:-1]
            tokens = [token for token in re.split(r"[,\s]+", body) if token]
            pairs = [token.split("=", 1) for token in tokens]
            keys = "".join(pair[0] for pair in pairs)
            if any(len(pair) != 2 for pair in pairs) or keys not in ("XY", "XYZ", "XYZW", "RGBA"):
                raise ConvertError(f"default {text!r} for {type_name}")
            try:
                values = [float(pair[1]) for pair in pairs]
            except ValueError:
                raise ConvertError(f"default {text!r} for {type_name}") from None
        else:
            try:
                values = [float(part) for part in text.split(",")]
            except ValueError:
                raise ConvertError(f"default {text!r} for {type_name}") from None
        width = 1 if type_name == "genericNumeric" else FLOAT_WIDTH[type_name]
        if len(values) != width:
            raise ConvertError(f"default {text!r} for {type_name}")
        return struct.pack(f"<{width}f", *values)
    raise ConvertError(f"default {text!r} for {type_name}")


def pin_record(name, type_name, is_static=False):
    return {"name": name, "type": type_name, "isStatic": is_static}


def is_static_pin(pin):
    """UE static pin category (StaticType·StaticEnum) → Rocks static type (06.12.20 PUD117 — PinToTypeDefinition)."""
    return pin["type"]["category"] in STATIC_PIN_CATEGORIES


def map_pin(pin):
    return (pin["type"].get("object") or "").endswith("NiagaraParameterMap")


def uses_module_alias(name):
    """Map name the call context aliases: first part Module, or second part Module of three or more (6.12.7)."""
    parts = name.lower().split(".")
    return parts[0] == "module" or (len(parts) >= 3 and parts[1] == "module")


def ue_is_numeric(text):
    """UE TCString::IsNumeric: an optional sign, then digits with at most one dot."""
    body = text[1:] if text[:1] in ("-", "+") else text
    return body.count(".") <= 1 and all(char in "0123456789." for char in body)


def has_fname_number(name):
    """UE ParseNumberFromName: a _<number> suffix (no leading zero, at most 10 digits, below int32 max)."""
    digits = len(name) - len(name.rstrip("0123456789"))
    return (0 < digits < len(name) and name[-digits - 1] == "_" and digits <= FNAME_MAX_DIGITS
            and (digits == 1 or name[-digits] != "0") and int(name[-digits:]) < INT_MAX)


# UE 핀 bit(EdGraphPin.cpp 1903–1910): 기본값 무시·orphan 표지.
PIN_DEFAULT_IGNORED = 1 << 3
PIN_ORPHANED = 1 << 5
ZERO_PERSISTENT = "0" * 32


def same_pin_kind(expected, actual):
    """UE ReallocatePins keeps an old pin as it is when the new pin has its type or is numeric: a numeric new pin
    keeps the old type and value (bRetainOldTypeDueToNumerics, NiagaraNode.cpp 330–368). Unreal wildcard pins have no
    Plume type, so the type table rejects them before this."""
    return expected == actual or expected == "genericNumeric"


def value_changed(pin):
    """UE ReallocatePins counts a pin's value as the user's when it is not ignored and differs from the autogenerated
    default (NiagaraNode.cpp 379)."""
    return not pin.get("bits", 0) & PIN_DEFAULT_IGNORED and pin["default"] != pin["autoDefault"]


def droppable_stale_pin(pin):
    """UE ReallocatePins drops an unmatched old pin (NiagaraNode.cpp 376–390): no links, an ignored or
    autogenerated default, not already orphaned. A persistent id could match a renamed pin we cannot see."""
    bits = pin.get("bits", 0)
    return (not any(pin["links"]) and not bits & PIN_ORPHANED and pin.get("persistent", ZERO_PERSISTENT) == ZERO_PERSISTENT
            and not value_changed(pin))


def unique_call_name(candidate, taken):
    """UE FNiagaraUtilities::GetUniqueName: the base without a three-digit numeric suffix, then base001, base002, …

    UE compares names without their FName number (Foo_1 is Foo); a name with one is a ConvertError.
    """
    if candidate.lower() not in taken:
        return candidate
    if has_fname_number(candidate):
        raise ConvertError(f"call name {candidate!r} is not unique and has a UE name number suffix")
    base = candidate[:-3] if len(candidate) >= 3 and ue_is_numeric(candidate[-3:]) else candidate
    unique = base
    index = 1
    while unique.lower() in taken:
        unique = f"{base}{index:03d}"
        index += 1
    return unique


class Callees:
    """Rocks sources by UE path: asset id, version id, static input names."""

    def __init__(self, engine):
        self.root = Path(engine) / "SourceArt" / "Plume"
        self.by_asset = None

    def find(self, ue_ref):
        path = ref_name_path(ue_ref)
        return self.read(self.root / (path + ".rplumescript"), ())

    def source_of(self, asset):
        """The source path of a Rocks asset id (index of every source, built again when an id is missing)."""
        if self.by_asset is None or asset not in self.by_asset:
            self.by_asset = {}
            for source in self.root.rglob("*.rplumescript"):
                match = re.search(r"Asset id ([0-9a-f-]{36})", source.read_text(encoding="utf-8"))
                if match:
                    self.by_asset[match.group(1)] = source
        if asset not in self.by_asset:
            raise ConvertError(f"nested callee source missing: asset {asset}")
        return self.by_asset[asset]

    def read(self, source, visiting):
        """Callee facts; moduleAlias also holds when a nested call uses Module aliases (UE joins call names)."""
        if not source.exists():
            raise ConvertError(f"callee source missing: {source}")
        text = source.read_text(encoding="utf-8")
        match = re.search(r"Asset id ([0-9a-f-]{36})", text)
        if not match:
            raise ConvertError(f"callee has no asset id line: {source}")
        body = json.loads("".join(line for line in text.splitlines(True) if not line.startswith("//")))
        statics = set()
        required = {}
        inputs = {}
        outputs = {}
        takes_map = False
        module_alias = False
        nested = []
        for graph in body["graph"]["graphs"]:
            for node in graph["nodes"]:
                value = node["properties"]["value"]
                if node["type"] == "Plume.Input":
                    if value.get("usage") != "Parameter" or not value.get("exposed", True):
                        continue
                    if value["type"] == "parameterMap":
                        takes_map = True
                        continue
                    inputs[value["name"]] = value["type"]
                    if value.get("isStatic"):
                        statics.add(value["name"])
                    else:
                        required[value["name"]] = value.get("defaultValue", "") == ""
                elif node["type"] == "Plume.Output":
                    outputs.update((item["name"], item["type"]) for item in value.get("outputs", []))
                elif node["type"] in ("Plume.MapGet", "Plume.MapSet"):
                    names = [item["name"] for item in value["outputs"] + value["inputs"]]
                    module_alias = module_alias or any(uses_module_alias(name) for name in names)
                elif node["type"] == "Plume.Call" and value.get("script") and not value.get("function"):
                    # 포트 호출(스크립트 id 0·함수 이름)은 틀을 열지 않아 따라가지 않는다(09.21.14 PU8g4f).
                    nested.append(value["script"])
        for asset in nested:
            if module_alias:
                break
            nested_source = self.source_of(asset)
            if nested_source not in visiting:
                module_alias = self.read(nested_source, visiting + (source,))["moduleAlias"]
        return {"asset": match.group(1), "version": body["version"]["id"], "statics": statics,
                "noDefault": required, "inputs": inputs, "outputs": outputs, "takesMap": takes_map,
                "moduleAlias": module_alias}


def load_op_pins(engine):
    """Op name → (input pin names, output pin names) from PlumeOpTable.cpp."""
    text = (Path(engine) / "Source" / "Runtime" / "PlumeSchema" / "Private" / "PlumeOpTable.cpp").read_text(
        encoding="utf-8")
    arrays = {match.group(1): re.findall(r'\{"([^"]*)", PlumeTypes::(\w+)', match.group(2))
              for match in re.finditer(r"constexpr PlumeOpPin (\w+)\[\] = \{(.*?)\n\};", text, re.S)}
    ops = {}
    for block in text.split("PlumeOp{")[1:]:
        name = re.match(r'\.name = "([^"]+)"', block.strip())
        if not name:
            continue
        spans = re.findall(r"\.(inputs|outputs) = Span<const PlumeOpPin>\((\w*)\)", block)
        pins = {kind: arrays.get(array, []) for kind, array in spans}
        added = re.search(r"\.addedInputType = PlumeTypes::(\w+)", block)
        ops[name.group(1)] = (pins.get("inputs", []), pins.get("outputs", []), added.group(1) if added else "")
    return ops


def load_engine_constants(engine):
    """Engine constant names (Engine.*, Emitter.*) from PlumeEngineConstants.cpp."""
    text = (Path(engine) / "Source" / "Runtime" / "Plume" / "Private" / "PlumeEngineConstants.cpp").read_text(
        encoding="utf-8")
    table = re.search(r"EngineConstantTable\[\] = \{(.*?)\n\};", text, re.S)
    if not table:
        raise ConvertError("PlumeEngineConstants.cpp has no EngineConstantTable")
    return set(re.findall(r'\{"([^"]+)", ', table.group(1)))


def load_enum_arrays(text):
    """PlumeEnumValue 배열 이름 → {값: 항목 이름}(소스 글 하나)."""
    arrays = {}
    for match in re.finditer(r"constexpr PlumeEnumValue (\w+)\[\] = \{(.*?)\n\};", text, re.S):
        # clang-format이 긴 항목의 값을 다음 줄로 넘기므로 쉼표 뒤 공백은 줄바꿈도 받는다.
        rows = re.findall(r'\{"([^"]+)",\s+([^}]+)\}', match.group(2))
        entries = {}
        for index, (name, value) in enumerate(rows):
            # 값이 enum 상수(static_cast)인 테이블은 배열 차례가 값이다.
            number = value.strip()
            entries[int(number) if re.fullmatch(r"-?\d+", number) else index] = name
        arrays[match.group(1)] = entries
    return arrays


def load_rocks_enums(engine):
    """Rocks enum type name → entry names by value, from the Plume enum registration tables."""
    tables = {}
    for rel in ROCKS_ENUM_SOURCES:
        text = (Path(engine) / "Source" / rel).read_text(encoding="utf-8")
        arrays = load_enum_arrays(text)
        for type_name, array in re.findall(r"\{(Plume\w+)TypeName,\s*Span<const PlumeEnumValue>\((\w+)\)\}", text):
            if array not in arrays:
                raise ConvertError(f"{rel}: {type_name} table {array} not found")
            tables[type_name] = arrays[array]
    for type_name, (rel, array) in ROCKS_MODULE_ENUM_TABLES.items():
        arrays = load_enum_arrays((Path(engine) / "Source" / rel).read_text(encoding="utf-8"))
        if array not in arrays:
            raise ConvertError(f"{rel}: {type_name} table {array} not found")
        tables[type_name] = arrays[array]
    return tables


class Enums:
    """UE enum value and case names (06.12.19 PUD111): UE enum packages give the values (enumNames) and
    display strings (DisplayNameMap); C++ enums come from NATIVE_ENUMS. Rocks entry names come from the Plume
    enum tables by value."""

    def __init__(self, content, engine):
        self.content = Path(content) if content else None
        self.rocks = load_rocks_enums(engine)
        self.cache = {}

    def table(self, ref):
        """[(key, display)] in value order; key is the UE default text (NewEnumeratorN or C++ entry name)."""
        if ref in self.cache:
            return self.cache[ref]
        name = ref_name(ref)
        if name in NATIVE_ENUMS:
            rows = [(entry, entry) for entry in NATIVE_ENUMS[name]]
        else:
            if self.content is None:
                raise ConvertError(f"enum {ref} needs the Niagara content dir")
            path = ref.split(".", 1)[0]
            if not path.startswith("/Niagara/"):
                raise ConvertError(f"enum outside /Niagara: {ref}")
            from uasset_reader import read_exports
            exports = read_exports(self.content / (path[len("/Niagara/"):] + ".uasset"))
            enum = next((e for e in exports if e.get("class") == "UserDefinedEnum"), None)
            if enum is None:
                raise ConvertError(f"{ref}: no UserDefinedEnum export")
            displays = {key: value["text"] for key, value in enum["props"].get("DisplayNameMap", [])}
            values = sorted(((value, full.split("::", 1)[1]) for full, value in enum["enumNames"]))
            if values and values[-1][1].endswith("_MAX"):
                values = values[:-1]
            if [value for value, _ in values] != list(range(len(values))):
                raise ConvertError(f"{ref}: enum values are not 0..n-1")
            rows = []
            for _, key in values:
                if key not in displays:
                    raise ConvertError(f"{ref}: {key} has no display name")
                rows.append((key, displays[key]))
        rocks_name = rocks_type(ref)
        entries = self.rocks.get(rocks_name)
        if entries is None or sorted(entries) != list(range(len(rows))):
            raise ConvertError(f"{ref}: UE has {len(rows)} entries, Rocks {rocks_name} {sorted(entries or {})}")
        self.cache[ref] = rows
        return rows

    def value(self, ref, text):
        if ref_name(ref) == "ECollisionChannel" and text in COLLISION_CHANNEL_UNMAPPED:
            raise ConvertError(f"ECollisionChannel value {text} has no Rocks collision channel")
        text = ENUM_VALUE_REDIRECTS.get(ref_name(ref), {}).get(text, text)
        for value, (key, _) in enumerate(self.table(ref)):
            if key == text:
                return value
        raise ConvertError(f"{ref}: unknown enum default {text!r}")

    def case_name(self, ref, display):
        """UE static switch case display string → Rocks entry name."""
        native = ref_name(ref) in NATIVE_ENUMS
        meta = NATIVE_ENUM_DISPLAY.get(ref_name(ref), {})
        for value, (key, shown) in enumerate(self.table(ref)):
            if native and key in meta:
                matched = display == meta[key]
            elif native:
                matched = display.replace(" ", "") == key.replace("_", "")
            else:
                matched = display == shown
            if matched:
                return self.rocks[rocks_type(ref)][value]
        raise ConvertError(f"{ref}: unknown enum case {display!r}")


class UeScripts:
    """UE script packages under the Niagara content dir: exposed version and per-version script source."""

    def __init__(self, content, preloaded=None):
        # preloaded: UE 경로 → export 목록(시험이 UE 콘텐츠 없이 피호출 패키지를 넣는다 — 판은 모른다).
        self.content = Path(content) if content else None
        self.cache = dict(preloaded or {})
        self.versions = {}

    def exports(self, path):
        if path not in self.cache:
            if self.content is None:
                raise ConvertError(f"{path}: reading the UE package needs the Niagara content dir")
            from uasset_reader import read_exports
            versions = {}
            self.cache[path] = read_exports(self.content / (path + ".uasset"), versions)
            self.versions[path] = versions.get(NIAGARA_CUSTOM_VERSION_GUID)
        return self.cache[path]

    def niagara_version(self, path):
        """패키지의 Niagara custom version(없거나 시험이 넣은 패키지면 None — PUD603)."""
        self.exports(path)
        return self.versions.get(path)

    def script(self, path):
        for export in self.exports(path):
            if export.get("class") == "NiagaraScript":
                return export["props"]
        raise ConvertError(f"{path}: no NiagaraScript export")

    def exposed(self, path):
        return self.script(path).get("ExposedVersion", "")

    def call_version(self, path, selected, where):
        """The version a call uses (UE GetScriptData 463–471·FixupFunctionScriptVersion 999–1026 — PUD386).

        None for a callee without versioning (UE uses VersionData[0] and clears the selection). An empty
        selection of a versioned callee is its first version, not the exposed one. A selection missing from
        VersionData is an error: UE falls back to the exposed version with a translator warning.
        """
        script = self.script(path)
        if not script.get("bVersioningEnabled"):
            return None
        versions = [data["Version"]["VersionGuid"] for data in script.get("VersionData", [])]
        if not versions:
            raise ConvertError(f"{where}: {path} has no version data")
        if not selected:
            return versions[0]
        if selected not in versions:
            raise ConvertError(f"{where}: {path} version {selected} does not exist (Unreal would use the exposed "
                               "version with a warning)")
        return selected

    def call_source(self, path, version):
        """The graph source export of the version call_version chose (None → VersionData[0])."""
        if version is None:
            data = self.script(path).get("VersionData", [])
            if not data:
                raise ConvertError(f"{path}: no version data")
            return data[0]["Source"]["ref"].rsplit(".", 1)[-1]
        return self.source_for(path, version)

    def source_for(self, path, version):
        for data in self.script(path).get("VersionData", []):
            if data["Version"]["VersionGuid"] == version:
                return data["Source"]["ref"].rsplit(".", 1)[-1]
        raise ConvertError(f"{path}: no version {version}")


def ref_name_path(ue_ref):
    # "/Niagara/Functions/V2/CalculateRandomRange.CalculateRandomRange" → "Functions/V2/CalculateRandomRange"
    path = ue_ref.split(".", 1)[0]
    if not path.startswith("/Niagara/"):
        raise ConvertError(f"callee outside /Niagara: {ue_ref}")
    return path[len("/Niagara/"):]


def convert(spec):
    exports = spec["ue_exports"]
    source = spec["source"]
    graph_export = None
    for export in exports:
        if export.get("class") == "NiagaraGraph" and (export.get("outer") or "").endswith(source):
            graph_export = export
    if graph_export is None:
        raise ConvertError(f"no graph for {source}")
    graph_outer = f"{graph_export['outer']}.{graph_export['name']}"
    by_name = {export["name"]: export for export in exports if export.get("outer") == graph_outer}
    order = [ref_name(item["ref"]) for item in graph_export["props"]["Nodes"]]
    callees = Callees(spec["engine"])
    engine_constants = load_engine_constants(spec["engine"])
    constant_spelling = {constant.lower(): constant for constant in engine_constants}

    def check_constant_case(where, text):
        """A name that is an engine constant only when case is ignored would read a variable (PUD390)."""
        spelled = constant_spelling.get(text.lower())
        if spelled is not None and spelled != text:
            raise ConvertError(f"{where}: {text!r} differs from the engine constant {spelled!r} only in case")
    prefix = spec["path"] + "/"
    exports_by_path = {f"{export['outer']}.{export['name']}" if export.get("outer") else export["name"]: export
                       for export in exports}
    # 포트 기본값 표(09.11.8 — Input 노드마다 원소 하나)와 같은 이름 Input의 DI 칸(같아야 한다 — 09.11.9).
    port_defaults = []
    port_inputs = {}
    warnings = spec.get("warnings")
    if warnings is None:
        warnings = []

    # StaticMesh 포트 호출 가운데 결과가 UE와 일부러 다를 수 있는 함수(판 올리기 뒤 이름 — 9.20.12 PU8g3d).
    static_mesh_pud349 = set()

    def note_static_mesh_call(name, function, version):
        if function in STATIC_MESH_VC_FILTER_FUNCTIONS:
            warnings.append(f"{name}: {function} has no implementation in Unreal (neither CPU nor GPU); "
                            "the call is an unknown function")
        if version < 1:
            function = STATIC_MESH_V0_RENAMES.get(function, function)
        if function in STATIC_MESH_PUD349_FUNCTIONS:
            static_mesh_pud349.add(function)

    # SkeletalMesh 포트 호출 가운데 결과가 UE와 일부러 다를 수 있는 함수(판 올리기 뒤 이름 — 9.21.11 PU8g4e).
    skeletal_mesh_pud368 = set()

    def note_skeletal_mesh_call(name, function, version):
        if function in SKELETAL_MESH_DEPRECATED_FUNCTIONS:
            warnings.append(f"{name}: calls {function}, which is deprecated in Unreal (use GetSkinnedTriangleData "
                            "or GetSkinnedTriangleDataWS); the call is an unknown function")
        # 판 올리기 1–3은 차례로 닿는다(판 0의 RandomVertex는 판 < 2에서 RandomFilteredVertex가 된다).
        for limit, renames in ((1, SKELETAL_MESH_V0_RENAMES), (2, SKELETAL_MESH_V1_RENAMES),
                               (3, SKELETAL_MESH_V2_RENAMES)):
            if version < limit:
                function = renames.get(function, function)
        if function in SKELETAL_MESH_PUD368_FUNCTIONS:
            skeletal_mesh_pud368.add(function)

    def channel_call(name, port_class, function, version):
        """채널 포트 호출의 함수·판 검사(12.15.13 PU11c1c). 판 0 SpawnConditional은 Emitter ID 핀이 없다(UE
        UpgradeFunctionCall이 핀을 연결 없이 더할 뿐이라 만들 이미터를 정할 수 없다)."""
        functions = CHANNEL_FUNCTIONS[port_class]
        short = port_class[len(DATA_INTERFACE_PREFIX):]
        if function not in functions:
            raise ConvertError(f"{name}: unknown {short} function {function}")
        if function == "SpawnConditional" and version == 0:
            raise ConvertError(f"{name}: SpawnConditional version 0 has no Emitter ID pin; connect it in UE and "
                               "save the graph again")
        if version != functions[function]:
            raise ConvertError(f"{name}: {short} function {function} version {version} is not "
                               f"{functions[function]}")

    def collision_query_pins(name, export, function, version):
        """CollisionQuery 포트 호출 검사와 판 4 전 위치 핀 타입(9.22.2 PU8g5c). GPU 함수는 "unknown function"
        ConvertError다(PU9까지 서술에 없다). 판 4 전 vec3 위치 핀은 UE ReallocatePins(PUD387)처럼 새 position 핀과
        짝이고 값은 새 핀 기본값으로 돌아간다. 연결이나 고친 값이 있으면 조용한 손실·변환이라 ConvertError다.
        돌려주는 값은 (방향, 핀 이름) → 새 타입이다."""
        if function in COLLISION_QUERY_GPU_FUNCTIONS:
            raise ConvertError(f"{name}: CollisionQuery function {function} runs on the GPU only (Plume PU9); "
                               "the call is an unknown function")
        if function not in COLLISION_QUERY_FUNCTIONS:
            raise ConvertError(f"{name}: unknown CollisionQuery function {function}")
        retyped_pins = {}
        if version >= COLLISION_QUERY_POSITION_VERSION:
            return retyped_pins
        for direction, pin_name_text in COLLISION_QUERY_POSITION_PINS:
            for pin in real_pins(export, direction):
                if pin["name"] != pin_name_text or pin_type(pin) != "vec3":
                    continue
                if pin.get("persistent", ZERO_PERSISTENT) != ZERO_PERSISTENT or pin.get("bits", 0) & PIN_ORPHANED:
                    # UE는 Guid·orphan 핀을 이름으로 짝짓지 않는다(PUD387) — 짝을 짐작하지 않는다.
                    raise ConvertError(f"{name}: {function} version {version} has a vec3 {direction}put "
                                       f"{pin_name_text!r} that is orphaned or has a pin Guid")
                if linked(pin):
                    raise ConvertError(f"{name}: {function} version {version} has a vec3 {direction}put "
                                       f"{pin_name_text!r} with a link; Unreal would move the link onto the position "
                                       "pin")
                if direction == "in" and value_changed(pin):
                    raise ConvertError(f"{name}: {function} version {version} has a vec3 input {pin_name_text!r} "
                                       "with a set value; Unreal would reset the value")
                retyped_pins[(direction, pin_name_text)] = "position"
        return retyped_pins

    def node_id(name):
        return str(uuid.uuid5(NAMESPACE, prefix + name))

    pins_by_id = {}
    for name in order:
        export = by_name.get(name)
        if export is None:
            raise ConvertError(f"graph node {name} has no export")
        for pin in export.get("pins") or []:
            if pin:
                pins_by_id[(name, pin["name"], pin["direction"])] = pin

    # UE 연산 노드 핀은 이름을 바꿀 수 있다(예: 출력 "Cos(theta)"). Rocks 연산 핀은 연산 테이블 이름이라 차례로 맞춘다.
    op_pins = load_op_pins(spec["engine"])
    alias = {}
    generic = {}
    added_inputs = {}
    for name in order:
        export = by_name[name]
        if export["class"] != "NiagaraNodeOp":
            continue
        op_name = export["props"]["OpName"]
        if op_name not in op_pins:
            raise ConvertError(f"{name}: op {op_name} is not in the Rocks op table")
        # UE 더한 핀(AddedPins)은 표 핀 뒤에 온다. Rocks addedInputs로 옮기고 이름은 그대로 둔다.
        added_names = [item["PinName"] for item in export["props"].get("AddedPins", [])]
        if added_names and not op_pins[op_name][2]:
            raise ConvertError(f"{name}: {op_name} takes no added inputs")
        added_inputs[name] = []
        # UE bAllStatic은 Rocks static 접기가 대신한다. 일부만 static인 Op는 막는다(06.12.20 PUD117).
        statics_seen = {is_static_pin(pin) for pin in export.get("pins") or []
                        if pin and pin["type"]["category"] != "Misc" and pin["name"] != "Add"}
        if len(statics_seen) > 1:
            raise ConvertError(f"{name}: {op_name} mixes static and non-static pins")
        for direction, rocks_pins in (("in", op_pins[op_name][0]), ("out", op_pins[op_name][1])):
            rocks_names = [pin[0] for pin in rocks_pins]
            ue_pins = [pin for pin in export.get("pins") or []
                       if pin and pin["direction"] == direction and pin["type"]["category"] != "Misc"
                       and pin["name"] != "Add"]
            if direction == "in" and added_names:
                extra = ue_pins[len(rocks_names):]
                if [pin["name"] for pin in extra] != added_names:
                    raise ConvertError(f"{name}: added pins {added_names} do not follow the table pins")
                for pin in extra:
                    alias[(name, "in", pin["name"])] = pin["name"]
                    generic[(name, "in", pin["name"])] = op_pins[op_name][2] == "GenericNumeric"
                    added_inputs[name].append(pin_record(pin["name"], pin_type(pin)))
                ue_pins = ue_pins[:len(rocks_names)]
            if len(ue_pins) != len(rocks_names):
                raise ConvertError(f"{name}: {op_name} has {len(ue_pins)} {direction} pins, Rocks {len(rocks_names)}")
            for pin, (rocks_name, rocks_type_name) in zip(ue_pins, rocks_pins):
                alias[(name, direction, pin["name"])] = rocks_name
                generic[(name, direction, rocks_name)] = rocks_type_name == "GenericNumeric"

    # enum static switch 경우 핀: UE "<출력> if <표시 문자열>" → Rocks "<출력> if <항목 이름>"(PUD111).
    enums = Enums(spec.get("content"), spec["engine"])
    ue_scripts = UeScripts(spec.get("content"), spec.get("ue_callees"))
    for name in order:
        export = by_name[name]
        if export["class"] != "NiagaraNodeStaticSwitch":
            continue
        data = export["props"].get("SwitchTypeData") or {}
        if data.get("SwitchType", "").split("::")[-1] != "Enum":
            continue
        for pin in export.get("pins") or []:
            if pin and pin["direction"] == "in" and " if " in pin["name"]:
                output, display = pin["name"].rsplit(" if ", 1)
                alias[(name, "in", pin["name"])] = f"{output} if {enums.case_name(data['Enum']['ref'], display)}"

    def pin_name(node, direction, name):
        return alias.get((node, direction, name), name)

    def pin_default(pin, type_name):
        ref = pin["type"].get("object") or ""
        return parse_default(pin["default"], type_name, lambda text: enums.value(ref, text))

    def source_of(label):
        """Link label "Node.Pin" of an input pin → (node, pin) after reroutes."""
        node, pin_name = label.split(".", 1)
        while node.startswith("NiagaraNodeReroute_"):
            reroute_in = pins_by_id[(node, "InputPin", "in")]
            links = [link["label"] for link in reroute_in["links"] if link]
            if len(links) != 1:
                raise ConvertError(f"reroute {node} has {len(links)} inputs")
            node, pin_name = links[0].split(".", 1)
        if by_name[node]["class"] == "NiagaraNodeInput":
            pin_name = "Output"
        return node, alias.get((node, "out", pin_name), pin_name)

    def ue_source_pin(label):
        """Link label of an input pin → the UE output pin it reads after reroutes."""
        node, pin_name = label.split(".", 1)
        while node.startswith("NiagaraNodeReroute_"):
            links = [link["label"] for link in pins_by_id[(node, "InputPin", "in")]["links"] if link]
            node, pin_name = links[0].split(".", 1)
        return node, pins_by_id[(node, pin_name, "out")]

    # 같은 이름 Input 노드는 UE에서 노드 배열 첫 노드의 차례 값만 쓰인다(FindInputNodes 중복 거르기).
    # 가져온 그래프는 노드 차례를 지키지 않으므로, 같은 이름 노드 모두에 그 값을 둔다.
    first_sort = {}
    for name in order:
        export = by_name[name]
        if export["class"] == "NiagaraNodeInput":
            first_sort.setdefault(export["props"]["Input"]["name"], int(export["props"].get("CallSortPriority", 0)))

    nodes = []
    edges = []
    statics = {}
    for export in exports:
        if export.get("class") == "NiagaraScriptVariable" and source in (export.get("outer") or "").split("."):
            props = export.get("props", {})
            if props.get("bIsStaticSwitch"):
                variable = props["Variable"]
                meta = props.get("Metadata") or {}
                type_name = rocks_type(variable["type"]["ClassStructOrEnum"]["ref"])
                default = int(props.get("StaticSwitchDefaultValue", 0))
                if type_name == "PlumeCollisionChannel" and not 0 <= default < len(NATIVE_ENUMS["ECollisionChannel"]):
                    # 정수로 저장된 채널 값도 이름과 같은 규칙이다(9.22.7 — 64 이상은 대응이 없다).
                    raise ConvertError(f"{variable['name']}: ECollisionChannel value {default} has no Rocks "
                                       "collision channel")
                if type_name == "bool" and default:
                    default = -1
                statics[variable["name"]] = {"type": type_name, "default": default,
                                             "sort": int(meta.get("EditorSortPriority", 0))}

    def add(name, kind, properties_type, value, export, defaults=None):
        props = export.get("props", {}) if export else {}
        item = {"id": node_id(name), "type": kind, "typeVersion": 1,
                "properties": {"type": properties_type, "value": value}}
        if defaults:
            item["inputDefaults"] = {key: {"type": "PlumePinValue", "value": {"value": b64(raw)}}
                                     for key, raw in defaults.items()}
        item["layout"] = {"x": float(props.get("NodePosX", 0)), "y": float(props.get("NodePosY", 0))}
        nodes.append(item)

    def real_pins(export, direction):
        return [pin for pin in export.get("pins") or []
                if pin and pin["direction"] == direction and pin["type"]["category"] != "Misc"
                and pin["name"] != "Add"]

    # 펼친 호출(PUD110)의 출력은 펼친 그래프 안 근원(node id, 핀)으로 바꿔 잇는다.
    redirect = {}

    def output_key(node, pin):
        """Rocks key of output `pin`: Plume.Call and Plume.Convert outputs named like an input are "<name>#Out" (PUD100·PUD115)."""
        export = by_name[node]
        if export["class"] not in ("NiagaraNodeConvert", "NiagaraNodeFunctionCall"):
            return pin
        dropped = set(plans.get(node, {}).get("drop", ()))
        inputs = {pin_name(node, "in", item["name"]) for item in real_pins(export, "in")
                  if ("in", item["name"]) not in dropped}
        return pin + SHARED_OUTPUT_SUFFIX if pin in inputs else pin

    def source_ref(label):
        node, pin = source_of(label)
        if (node, pin) in redirect:
            return list(redirect[(node, pin)])
        return [node_id(node), output_key(node, pin)]

    def wire_inputs(name, export, skip=()):
        for pin in real_pins(export, "in"):
            if pin["name"] in skip:
                continue
            for link in linked(pin):
                connect(link["label"], name, pin)

    def connect(label, name, pin, target_pin=None, target_type=None, target_id=None):
        """Edge from a UE link into (name, pin). vec3 ↔ position links get a component Convert (06.12.19 PUD110).
        target_pin·target_type name a Rocks pin that is not the UE pin's own (a map get default pin is
        "<output> Default" of the output's type). target_id names a Rocks node that is not the UE node's own (a node
        of an inlined call graph — 9.23.5 PU8h3)."""
        target = [target_id or node_id(name), target_pin or pin_name(name, "in", pin["name"])]
        source_name, source = ue_source_pin(label)
        # 옛 버전 호출의 retype 핀은 노출 판 타입이다(PUD110 — TransformPosition 1.0 vec3 → position).
        from_type = retyped.get((source_name, "out", source["name"])) or pin_type(source)
        to_type = target_type or retyped.get((name, "in", pin["name"])) or pin_type(pin)
        if {from_type, to_type} != {"vec3", "position"}:
            edges.append({"from": source_ref(label), "to": target})
            return
        key = f"{name}/{target_pin or pin['name']} Convert" if target_id is None else \
            f"{name}/{target_id}/{target_pin} Convert"
        source_node = by_name[label.split(".", 1)[0]].get("props", {})
        target_node = by_name[name].get("props", {})
        nodes.append({
            "id": node_id(key), "type": "Plume.Convert", "typeVersion": 1,
            "properties": {"type": "PlumeConvertNodeProperties", "value": {
                "inputs": [pin_record("Input", from_type)], "outputs": [pin_record("Output", to_type)],
                "connections": [{"fromPin": "Input", "fromComponent": axis, "toPin": "Output", "toComponent": axis}
                                for axis in "XYZ"]}},
            "layout": {"x": (float(source_node.get("NodePosX", 0)) + float(target_node.get("NodePosX", 0))) / 2,
                       "y": (float(source_node.get("NodePosY", 0)) + float(target_node.get("NodePosY", 0))) / 2}})
        edges.append({"from": source_ref(label), "to": [node_id(key), "Input"]})
        edges.append({"from": [node_id(key), "Output"], "to": target})

    def literal_defaults(export, typed=True):
        node = export["name"]
        defaults = {}
        pin_types = []
        for pin in real_pins(export, "in"):
            if linked(pin):
                continue
            type_name = pin_type(pin)
            if type_name == "genericNumeric":
                type_name = "float"
            raw = pin_default(pin, type_name)
            if raw is None:
                # UE 핀의 빈 기본값 문자열은 그 타입의 0이다(연결 없는 literal 핀 — 노드 종류와 무관).
                raw = zero_bytes(type_name)
            defaults[pin_name(node, "in", pin["name"])] = raw
            if typed and generic.get((node, "in", pin_name(node, "in", pin["name"])), True):
                pin_types.append(pin_record(pin_name(node, "in", pin["name"]), type_name))
        return defaults, (pin_types if typed else None)

    def var_outputs(props):
        return [pin_record(var["name"], rocks_type(var["type"]["ClassStructOrEnum"]["ref"]))
                for var in props["OutputVars"]]

    def dangling(label):
        """True when the link comes from a reroute chain that ends in an unlinked reroute input."""
        node = label.split(".", 1)[0]
        while node.startswith("NiagaraNodeReroute_"):
            links = [link["label"] for link in pins_by_id[(node, "InputPin", "in")]["links"] if link]
            if not links:
                return True
            node = links[0].split(".", 1)[0]
        return False

    def linked(pin):
        # UE 컴파일 그래프는 reroute를 따라가고, 입력 없는 reroute에서 끝나면 연결 없음이다
        # (NiagaraGraphDigest TraceThroughIgnoredNodes — 받는 핀은 자기 기본값을 쓴다).
        return [link for link in pin["links"] if link and not dangling(link["label"])]

    def forward_targets(label):
        """Link label of an output pin's link → non-reroute (node, pin) targets after reroutes."""
        node, pin = label.split(".", 1)
        if not node.startswith("NiagaraNodeReroute_"):
            return [(node, pin)]
        found = []
        for link in linked(pins_by_id[(node, "OutputPin", "out")]):
            found.extend(forward_targets(link["label"]))
        return found

    def check_dropped_map(name, pin):
        """A dropped map link keeps the map history order only when every node that receives the call's
        results is a MapSet whose map chain already reaches the dropped link's origin (06.12.19 PUD110)."""
        links = linked(pin)
        if not links:
            return
        origin = source_of(links[0]["label"])[0]
        consumers = set()
        for out in real_pins(by_name[name], "out"):
            for link in linked(out):
                consumers.update(node for node, _ in forward_targets(link["label"]))
        if not consumers:
            raise ConvertError(f"{name}: dropped map link but no result is used")
        for consumer in consumers:
            if by_name[consumer]["class"] != "NiagaraNodeParameterMapSet":
                raise ConvertError(f"{name}: dropped map link and result goes to {consumer}, not a MapSet")
            seen = set()
            stack = [consumer]
            reached = False
            while stack and not reached:
                current = stack.pop()
                if current in seen:
                    continue
                seen.add(current)
                reached = current == origin
                for item in real_pins(by_name[current], "in"):
                    if (item["type"].get("object") or "").endswith("NiagaraParameterMap"):
                        stack.extend(source_of(link["label"])[0] for link in linked(item))
            if not reached:
                raise ConvertError(f"{name}: dropped map link origin {origin} is not on {consumer}'s map chain")

        # 1.0 피호출이 맵에서 읽는 이름은 외부 상수뿐이어야 한다(입구 평가에서 빠지는 이름 — 결과가 같다).
        props = by_name[name]["props"]
        path = ref_name_path(props["FunctionScript"]["ref"])
        callee_source = ue_scripts.call_source(path, call_versions[name])
        for export in ue_scripts.exports(path):
            if export.get("class") != "NiagaraNodeParameterMapGet":
                continue
            if callee_source not in (export.get("outer") or "").split("."):
                continue
            for out in export.get("pins") or []:
                if out and out["direction"] == "out" and out["type"]["category"] != "Misc" \
                        and out["name"] != "Add" and out["name"] not in engine_constants:
                    raise ConvertError(f"{name}: dropped map but {path} reads {out['name']!r} from it")

    # 호출 계획(06.12.19 PUD110·PUD113): 옛 버전 처리, 맵을 받는 피호출의 Source 핀, 노출 판 핀 이름.
    plans = {}
    retyped = {}
    call_versions = {}
    for name in order:
        export = by_name[name]
        if export["class"] == "NiagaraNodeOutput":
            pins = real_pins(export, "in")
            if spec["role"] in ("Function", "DynamicInput"):
                # 함수·동적 입력 출력 노드 핀은 outputs 이름이다(PlumeSchema UsesOutputList — PUD389). UE는 핀을 차례로 Outputs에 맞춘다
                # (Translator->Output — 핀 이름이 옛 변수 이름이어도 된다, 예: EmitterChangeState "Source").
                variables = export["props"].get("Outputs", [])
                if len(variables) != len(pins):
                    raise ConvertError(f"{name}: {len(pins)} output pins for {len(variables)} outputs")
                for pin, variable in zip(pins, variables):
                    alias[(name, "in", pin["name"])] = variable["name"]
            else:
                for pin in pins:
                    if pin_type(pin) == "parameterMap":
                        alias[(name, "in", pin["name"])] = "Source"
        if export["class"] == "NiagaraNodeOutputTag":
            # 맵 핀은 Source·Dest다(Rocks OutputTag 고정 핀 — 06.12.20 PUD117).
            for direction, key in (("in", "Source"), ("out", "Dest")):
                maps = [pin for pin in real_pins(export, direction) if map_pin(pin)]
                if len(maps) != 1:
                    raise ConvertError(f"{name}: output tag has {len(maps)} {direction} map pins")
                alias[(name, direction, maps[0]["name"])] = key
        if export["class"] != "NiagaraNodeFunctionCall":
            continue
        props = export["props"]
        ref = (props.get("FunctionScript") or {}).get("ref")
        if not ref:
            plans[name] = {"port": True}
            # exec 포트 함수의 맵 핀은 Rocks Source·Dest다(PlumeMakePortCallPins 차례 — 9.7.4·9.15.7 PU8f4).
            for direction, key in (("in", "Source"), ("out", "Dest")):
                maps = [pin for pin in real_pins(export, direction) if pin_type(pin) == "parameterMap"]
                if len(maps) > 1:
                    raise ConvertError(f"{name}: port call has {len(maps)} {direction} map pins")
                if maps and not props.get("Signature", {}).get("bRequiresExecPin"):
                    raise ConvertError(f"{name}: port call has a map pin but no exec pin flag")
                if maps:
                    alias[(name, direction, maps[0]["name"])] = key
            continue
        path = ref_name_path(ref)
        version = ue_scripts.call_version(path, props.get("SelectedScriptVersion") or "", name)
        call_versions[name] = version
        rule = {}
        if version is not None and version != ue_scripts.exposed(path):
            rule = OLD_VERSIONS.get((path, version))
            if rule is None:
                raise ConvertError(f"{name}: {path} version {version} is not exposed and has no rule")
        interface_only = [(direction, pin) for callee_path, direction, pin in sorted(INTERFACE_ONLY_PINS)
                          if callee_path == path]
        if interface_only:
            rule = dict(rule, drop=list(rule.get("drop", ())) + interface_only)
        plans[name] = rule
        if rule.get("inline"):
            continue
        callee = callees.find(ref)
        for pin in real_pins(export, "in") + real_pins(export, "out"):
            direction = pin["direction"]
            if (direction, pin["name"]) in rule.get("drop", ()):
                continue
            if direction == "in" and pin_type(pin) == "parameterMap":
                if not callee["takesMap"]:
                    raise ConvertError(f"{name}: map pin {pin['name']!r} but {path} takes no map")
                alias[(name, "in", pin["name"])] = "Source"
                continue
            rocks_name = rule.get("rename", {}).get(pin["name"], pin["name"])
            expected = (callee["inputs"] if direction == "in" else callee["outputs"]).get(rocks_name)
            actual = rule.get("retype", {}).get(pin["name"]) or pin_type(pin)
            persistent = pin.get("persistent", ZERO_PERSISTENT) != ZERO_PERSISTENT
            if expected is not None and not same_pin_kind(expected, actual) and not persistent \
                    and not pin.get("bits", 0) & PIN_ORPHANED:
                # UE ReallocatePins(PUD387)의 PinMatchPredicateGuid: 두 핀 모두 Guid가 없으면(정적 스위치가 아닌 호출
                # 핀은 늘 없다) 같은 이름이면 타입이 달라도 짝이다. 연결은 새 핀으로 옮기고 값은 새 핀 기본값으로
                # 되돌린다. 고친 값을 잃거나 다른 타입 연결이 되는 경우는 조용한 손실·변환이라 막고, 둘 다 없으면
                # 새 타입·피호출 기본값으로 다시 짝짓는다(UE 결과와 같다).
                if linked(pin):
                    raise ConvertError(f"{name}: {path} has a {expected} {direction}put {rocks_name!r} for a linked "
                                       f"{actual} pin; Unreal would move the link onto the {expected} pin")
                if value_changed(pin):
                    raise ConvertError(f"{name}: {path} has a {expected} {direction}put {rocks_name!r} for a "
                                       f"{actual} pin with a set value; Unreal would reset the value")
                rule = plans[name] = dict(rule, rematch={**rule.get("rematch", {}), (direction, pin["name"]): expected})
                alias[(name, direction, pin["name"])] = rocks_name
                continue
            if expected is None or not same_pin_kind(expected, actual):
                # UE ReallocatePins(PUD387)가 짝을 찾지 못한 옛 핀이다(같은 이름이 없거나, orphan 표지·Guid가 있어
                # 타입이 같아야 하는데 다르다). UE가 버리는 핀만 버리고, orphan으로 남는 핀(연결·고친 값 — UE
                # 컴파일은 말없이 건너뜀)은 조용한 손실이라 막는다.
                if not droppable_stale_pin(pin):
                    found = "no" if expected is None else f"a {expected}"
                    raise ConvertError(f"{name}: {path} has {found} {direction}put {rocks_name!r} for a "
                                       f"{actual} pin that Unreal would keep as an orphan")
                rule = plans[name] = dict(rule, drop=list(rule.get("drop", ())) + [(direction, pin["name"])])
                continue
            alias[(name, direction, pin["name"])] = rocks_name
            if pin["name"] in rule.get("retype", {}):
                retyped[(name, direction, pin["name"])] = rule["retype"][pin["name"]]

    # 호출 이름(06.12.24 PUD128): UE는 같은 그래프의 같은 이름 호출을 받아 별칭을 합친다(편집기
    # ComputeNodeName이 막지만 배포 EmitterState에 EmitterChangeState002가 둘이다). Plume 컴파일러는
    # 막으므로(6.12.7 규칙 2) 뒤 호출을 UE GetUniqueName처럼 다음 빈 이름으로 바꾼다. 이름이 결과에
    # 닿지 않을 때만이다: 피호출이 Module 별칭을 쓰지 않고 이 그래프 맵 이름에 그 마디가 없다
    # (라이브러리 스크립트 안 호출은 깊이 2 이상이라 즉시 상수 이름도 없다).
    graph_parts = set()
    for name in order:
        export = by_name[name]
        if export["class"] == "NiagaraNodeParameterMapGet":
            pins = real_pins(export, "out")
        elif export["class"] == "NiagaraNodeParameterMapSet":
            pins = real_pins(export, "in")
        else:
            continue
        for pin in pins:
            graph_parts.update(pin["name"].lower().split("."))
            check_constant_case(name, pin["name"])
    calls = [name for name in order
             if by_name[name]["class"] == "NiagaraNodeFunctionCall" and not plans[name].get("inline")]
    # 처음 나온 이름은 그대로 두고 모든 원래 이름을 먼저 차지한다(새 이름이 뒤 호출 이름과 겹치지 않게).
    # 포트 호출은 이름 겹침 판단에 넣지 않는다: 컴파일러가 포트 호출을 이름 검사에서 빼고(9.8.5절 검사 1)
    # 이름이 결과에 닿지 않아 UE 이름 그대로 둔다(PUD388).
    taken = {by_name[name]["props"]["FunctionDisplayName"].lower() for name in calls
             if not plans[name].get("port")}
    seen = set()
    call_names = {}
    for name in calls:
        export = by_name[name]
        display = export["props"]["FunctionDisplayName"]
        unique = display
        if plans[name].get("port"):
            call_names[name] = display
            continue
        if display.lower() in seen:
            unique = unique_call_name(display, taken)
            if callees.find(export["props"]["FunctionScript"]["ref"])["moduleAlias"]:
                raise ConvertError(f"{name}: call name {display!r} is not unique and the callee uses Module aliases")
            if display.lower() in graph_parts:
                raise ConvertError(f"{name}: call name {display!r} is not unique and a map name uses it")
        call_names[name] = unique
        seen.add(display.lower())
        taken.add(unique.lower())

    def inline_call(name, export):
        """Copies the selected version graph of the callee in place of the call (06.12.19 PUD110)."""
        props = export["props"]
        path = ref_name_path(props["FunctionScript"]["ref"])
        sub_text, _, _ = convert({
            "engine": spec["engine"], "content": spec.get("content"), "ue_exports": ue_scripts.exports(path),
            "source": ue_scripts.source_for(path, call_versions[name]), "path": f"{spec['path']}/{name}",
            "role": "Function", "asset_id": ZERO_GUID, "version_id": ZERO_GUID, "properties": {}, "header": [],
            "ue_callees": spec.get("ue_callees"), "niagara_version": ue_scripts.niagara_version(path)})
        body = json.loads("".join(line for line in sub_text.splitlines(True) if not line.startswith("//")))
        graph = body["graph"]["graphs"][0]
        by_id = {node["id"]: node for node in graph["nodes"]}
        inputs = {node["id"]: node["properties"]["value"] for node in graph["nodes"] if node["type"] == "Plume.Input"}
        outputs = {node["id"] for node in graph["nodes"] if node["type"] == "Plume.Output"}
        for node in graph["nodes"]:
            if node["id"] in inputs or node["id"] in outputs:
                continue
            if node["type"] == "Plume.Call":
                # 펼친 판 안의 호출은 그대로 옮긴다(9.23.5 PU8h3 — NormalizeDistanceRange 1.0이 DirectionAndLengthSafe
                # 옛 판을 부른다). UE에서는 피호출 그래프 안의 이름이라 부르는 쪽 호출과 겹치지 않으므로, 겹치면 UE
                # GetUniqueName 꼴로 새 이름을 준다. 이름이 Module 별칭·맵 이름에 닿는 피호출은 이름을 바꿀 수 없다.
                value = node["properties"]["value"]
                if not value.get("script") or value.get("function"):
                    raise ConvertError(f"{name}: inlined {path} calls a port function")
                unique = unique_call_name(value["name"], taken)
                if unique != value["name"]:
                    nested = callees.read(callees.source_of(value["script"]), ())
                    if nested["moduleAlias"]:
                        raise ConvertError(f"{name}: inlined call name {value['name']!r} is not unique and the callee "
                                           "uses Module aliases")
                    if value["name"].lower() in graph_parts:
                        raise ConvertError(f"{name}: inlined call name {value['name']!r} is not unique and a map name "
                                           "uses it")
                    value["name"] = unique
                taken.add(unique.lower())
            nodes.append(node)
        call_pins = {pin["name"]: pin for pin in real_pins(export, "in")}
        for edge in graph["edges"]:
            (from_id, from_pin), (to_id, to_pin) = edge["from"], edge["to"]
            if to_id in outputs:
                if from_id in inputs:
                    raise ConvertError(f"{name}: inlined {path} passes an input straight to an output")
                redirect[(name, to_pin)] = (from_id, from_pin)
            elif from_id in inputs:
                value = inputs[from_id]
                if value["isStatic"] or value["usage"] != "Parameter" or value["name"] not in call_pins:
                    raise ConvertError(f"{name}: inlined input {value['name']!r} has no call pin")
                pin = call_pins[value["name"]]
                if linked(pin):
                    # 펼친 판의 입력 타입으로 잇는다(vec3 ↔ position은 성분 Convert — UE 판 핀의 암묵 변환, PUD110).
                    for link in linked(pin):
                        connect(link["label"], name, pin, target_pin=to_pin, target_type=value["type"],
                                target_id=to_id)
                    continue
                target = by_id[to_id]
                if target["type"] == "Plume.Op":
                    raise ConvertError(f"{name}: inlined literal {value['name']!r} into an op pin")
                type_name = pin_type(pin)
                raw = pin_default(pin, type_name)
                target.setdefault("inputDefaults", {})[to_pin] = {
                    "type": "PlumePinValue", "value": {"value": b64(raw if raw is not None else zero_bytes(type_name))}}
            else:
                edges.append(edge)

    for name in order:
        export = by_name[name]
        cls = export["class"]
        props = export.get("props", {})
        if cls in ("NiagaraNodeReroute", "EdGraphNode_Comment"):
            continue
        if cls == "NiagaraNodeInput":
            value = props["Input"]
            usage = props.get("Usage", "ENiagaraInputNodeUsage::Parameter").split("::")[-1]
            exposure = props.get("ExposureOptions") or {}
            exposed = bool(exposure.get("bExposed", True))
            auto_bind = bool(exposure.get("bCanAutoBind", False))
            hidden = bool(exposure.get("bHidden", False))
            type_name = rocks_type(value["type"]["ClassStructOrEnum"]["ref"])
            data = bytes.fromhex(value.get("data", ""))
            if type_name in ("genericNumeric", "parameterMap", "dataPort") or type_name in PORT_CLASSES:
                data = b""
            di_ref = (props.get("DataInterface") or {}).get("ref") or ""
            if di_ref:
                # DI 하위 객체(09.11.9): Input 노드의 DataInterface package index → export → 그 class.
                di = exports_by_path.get(di_ref)
                if di is None:
                    raise ConvertError(f"{name}: data interface {di_ref!r} is not an export of the package")
                where = f"{name} {value['name']!r}"
                if di["class"] in CURVE_PORTS:
                    port, port_properties, lut = convert_curve_port(di["class"], di.get("props", {}), where,
                                                                    warnings)
                elif di["class"] in DATA_PORTS:
                    port, port_properties = convert_data_port(di["class"], di.get("props", {}), where,
                                                              warnings, spec.get("niagara_version"))
                    lut = None
                else:
                    raise ConvertError(f"{name}: data interface default of {value['name']!r} is a {di['class']} "
                                       "(no port rule)")
                if port != type_name:
                    raise ConvertError(f"{name}: data interface {di['class']} does not match the input type {type_name}")
                earlier = port_inputs.setdefault(value["name"], (port, port_properties))
                if earlier != (port, port_properties):
                    # UE 노출 입력은 이름마다 하나라 같은 이름 Input 노드의 DI 칸이 같아야 한다.
                    raise ConvertError(f"{name}: input {value['name']!r} has a different data interface default "
                                       "than an earlier node of the same name")
                port_defaults.append({"node": node_id(name), "class": port, "properties": port_properties})
                if spec.get("ue_luts") is not None and lut is not None:
                    spec["ue_luts"].append({"script": spec["path"], "node": node_id(name), "input": value["name"],
                                            "class": port, "lut": lut})
            elif type_name in PORT_CLASSES:
                raise ConvertError(f"{name}: port input {value['name']!r} has no data interface object")
            if exposed or not auto_bind or usage != "Parameter":
                check_constant_case(name, value["name"])
            if not exposed and auto_bind and usage == "Parameter":
                # 숨은 자동 binding 매개변수 Input은 엔진 상수 읽기다(6.12.15절 SimulationPosition 전례).
                # 다른 용도(TranslatorConstant·Attribute·SystemConstant)는 UE 값을 그대로 둔다.
                # UE FName은 대소문자를 가리지 않으므로 표 철자로 적는다(Emitter.Localspace — PUD390).
                spelled = constant_spelling.get(value["name"].lower())
                if spelled is None:
                    raise ConvertError(f"{name}: hidden auto-bind input {value['name']!r} is not an engine constant")
                value = dict(value, name=spelled)
                usage, auto_bind, hidden, data = "SystemConstant", False, False, b""
            add(name, "Plume.Input", "PlumeInputNodeProperties", {
                "exposed": exposed, "canAutoBind": auto_bind, "hidden": hidden, "name": value["name"],
                "type": type_name, "defaultValue": b64(data),
                "callSortPriority": first_sort[props["Input"]["name"]], "isStatic": False,
                "usage": INPUT_USAGE[usage], "required": bool(exposure.get("bRequired", True))}, export)
        elif cls == "NiagaraNodeOutput":
            outputs = [pin_record(var["name"], rocks_type(var["type"]["ClassStructOrEnum"]["ref"]))
                       for var in props.get("Outputs", [])]
            usage = props.get("ScriptType", "")
            add(name, "Plume.Output", "PlumeOutputNodeProperties",
                {"outputs": outputs if spec["role"] in ("Function", "DynamicInput") else [], "role": spec["role"], "stageId": ZERO_GUID},
                export)
            wire_inputs(name, export)
        elif cls == "NiagaraNodeOp":
            defaults, pin_types = literal_defaults(export)
            # 연결된 일반 수치 입력은 UE처럼 일반 수치로 둔다(enum 근원이어도 — 컴파일이 연결 타입으로 푼다,
            # UE ResolveNumericPins, 06.12.20 PUD119). enum 리터럴 핀은 literal_defaults가 pinTypes로 적는다.
            # pinTypes는 연산 테이블 핀만 받는다. 더한 입력의 타입은 addedInputs 목록 타입이다(06.12.19).
            added_names = {item["name"] for item in added_inputs.get(name, [])}
            pin_types = [item for item in pin_types if item["name"] not in added_names]
            value = {"addedInputs": added_inputs.get(name, []), "op": props["OpName"]}
            if pin_types:
                value["pinTypes"] = pin_types
            add(name, "Plume.Op", "PlumeOpNodeProperties", value, export, defaults or None)
            wire_inputs(name, export)
        elif cls == "NiagaraNodeCustomHlsl":
            signature = props["Signature"]
            code = spec.get("code", {}).get(name, props["CustomHlsl"].replace("\r\n", "\n"))
            add(name, "Plume.CustomCode", "PlumeCustomCodeNodeProperties", {
                "code": code, "gpuOnly": False, "expression": False,
                "inputs": [pin_record(item["name"], rocks_type(item["type"]["ClassStructOrEnum"]["ref"]))
                           for item in signature.get("Inputs", [])],
                "outputs": [pin_record(item["name"], rocks_type(item["type"]["ClassStructOrEnum"]["ref"]))
                            for item in signature.get("Outputs", [])]}, export)
            wire_inputs(name, export)
        elif cls == "NiagaraNodeConvert":
            ins = real_pins(export, "in")
            outs = real_pins(export, "out")
            by_pin_id = {pin["id"]: pin["name"] for pin in ins + outs}
            connections = []
            for item in props.get("Connections", []):
                connections.append({"fromPin": by_pin_id[item["SourcePinId"]],
                                    "fromComponent": ".".join(item["SourcePath"]),
                                    "toPin": by_pin_id[item["DestinationPinId"]],
                                    "toComponent": ".".join(item["DestinationPath"])})
            defaults, _ = literal_defaults(export, typed=False)
            add(name, "Plume.Convert", "PlumeConvertNodeProperties", {
                "inputs": [pin_record(pin["name"], pin_type(pin)) for pin in ins],
                "outputs": [pin_record(pin["name"], pin_type(pin)) for pin in outs],
                "connections": connections}, export, defaults or None)
            wire_inputs(name, export)
        elif cls in ("NiagaraNodeIf", "NiagaraNodeUsageSelector"):
            # 둘 다 고정 경우 입력(UE "<이름> if <경우>" — True·False, Particle·Emitter·System)이다.
            node_type = "Plume.If" if cls == "NiagaraNodeIf" else "Plume.UsageSelect"
            defaults, _ = literal_defaults(export, typed=False)
            add(name, node_type, "PlumePinListProperties", {"outputs": var_outputs(props)}, export, defaults or None)
            wire_inputs(name, export)
        elif cls == "NiagaraNodeSelect":
            # SelectorPinType을 읽지 못한 노드(네이티브 직렬화 — reader error 칸)는 Selector 핀 타입이다.
            # 둘 다 있으면 같아야 한다(06.12.20 PUD117).
            selector_pins = [pin for pin in real_pins(export, "in") if pin["name"] == "Selector"]
            pin_selector = pin_type(selector_pins[0]) if selector_pins else ""
            stored = props.get("SelectorPinType") or {}
            stored_ref = ((stored.get("ClassStructOrEnum") or {}).get("ref") or "") if "error" not in stored else ""
            selector = rocks_type(stored_ref) if stored_ref else pin_selector
            if not selector:
                raise ConvertError(f"{name}: select without a selector type")
            if pin_selector and selector != pin_selector:
                raise ConvertError(f"{name}: selector type {selector} but Selector pin {pin_selector}")
            defaults, _ = literal_defaults(export, typed=False)
            add(name, "Plume.Select", "PlumeSelectNodeProperties", {
                "selectorType": selector, "caseCount": int(props.get("NumOptionsPerVariable", 2)),
                "outputs": var_outputs(props)}, export, defaults or None)
            wire_inputs(name, export)
        elif cls == "NiagaraNodeStaticSwitch":
            data = props.get("SwitchTypeData") or {}
            switch_type = data.get("SwitchType", "ENiagaraStaticSwitchType::Bool").split("::")[-1]
            enum_type = rocks_type(data["Enum"]["ref"]) if switch_type == "Enum" else ""
            defaults, _ = literal_defaults(export, typed=False)
            # 컴파일러가 정하는 switch(SwitchConstant — Script.Usage 등)는 UE에 매개변수 이름이 없다.
            # SwitchConstant가 있으면 그것이 우선이고 이름은 버린다(UE IsSetByCompiler — PUD113).
            # 핀으로 정하는 switch(bExposeAsPin — UE IsSetByPin)는 Selector 핀의 static 값이 고르므로 이름이
            # 없어도 된다(Solve Forces and Velocity의 끌림 오프셋 — 06.12.20 PU4f3d).
            switch_constant = data.get("SwitchConstant", "") or ""
            expose_as_pin = bool(data.get("bExposeAsPin", False))
            input_parameter = "" if switch_constant else props.get("InputParameterName", "")
            if not input_parameter and not switch_constant and not expose_as_pin:
                raise ConvertError(f"{name}: static switch without a parameter name, a switch constant or a pin")
            add(name, "Plume.StaticSwitch", "PlumeStaticSwitchNodeProperties", {
                "switchType": {"Bool": "Bool", "Integer": "Integer", "Enum": "Enum"}[switch_type],
                "enumType": enum_type, "caseCount": int(props.get("NumOptionsPerVariable", 2)),
                "inputParameter": input_parameter, "exposeAsPin": expose_as_pin,
                "switchConstant": switch_constant, "outputs": var_outputs(props)},
                export, defaults or None)
            wire_inputs(name, export)
        elif cls == "NiagaraNodeParameterMapGet":
            # 기본값 핀(UE 이름 "None")은 출력과 persistent id로 짝지어 Rocks "<출력> Default"로 옮긴다(PUD113).
            ins = real_pins(export, "in")
            pairs = dict((output, default) for output, default in props.get("PinOutputToPinDefaultPersistentId", []))
            by_persistent = {pin["persistent"]: pin for pin in ins if pin["name"] != "Source"}
            defaults = {}
            outputs = []
            used = set()
            for out in real_pins(export, "out"):
                type_name = pin_type(out)
                outputs.append(pin_record(out["name"], type_name, is_static_pin(out)))
                default_pin = by_persistent.get(pairs.get(out["persistent"], ""))
                if default_pin is None or default_pin["id"] in used:
                    raise ConvertError(f"{name}: output {out['name']!r} has no default pin of its own")
                used.add(default_pin["id"])
                target = out["name"] + " Default"
                if linked(default_pin):
                    for link in linked(default_pin):
                        connect(link["label"], name, default_pin, target, type_name)
                    continue
                raw = pin_default(default_pin, type_name)
                if raw is None and type_name != "dataPort" and type_name not in PORT_CLASSES:
                    raw = zero_bytes(type_name)
                if raw is not None:
                    defaults[target] = raw
            if len(used) != len(by_persistent):
                raise ConvertError(f"{name}: default pins without an output")
            add(name, "Plume.MapGet", "PlumePinListProperties", {"inputs": [], "outputs": outputs}, export,
                defaults or None)
            wire_inputs(name, export, skip=("None",))
        elif cls == "NiagaraNodeParameterMapSet":
            values = [pin for pin in real_pins(export, "in") if pin["name"] != "Source"]
            defaults = {}
            for pin in values:
                if linked(pin):
                    continue
                type_name = pin_type(pin)
                raw = pin_default(pin, type_name)
                defaults[pin["name"]] = raw if raw is not None else zero_bytes(type_name)
            add(name, "Plume.MapSet", "PlumePinListProperties", {
                "inputs": [pin_record(pin["name"], pin_type(pin)) for pin in values], "outputs": []}, export,
                defaults or None)
            wire_inputs(name, export)
        elif cls == "NiagaraNodeOutputTag":
            # 컴파일 태그 노드(06.12.20 PUD117·PUD118): 맵 밖 입력 핀을 차례대로 inputs로 옮긴다(AddPin 제외).
            values = [pin for pin in real_pins(export, "in") if not map_pin(pin)]
            defaults = {}
            for pin in values:
                if linked(pin):
                    continue
                type_name = pin_type(pin)
                raw = pin_default(pin, type_name)
                defaults[pin["name"]] = raw if raw is not None else zero_bytes(type_name)
            severity = props.get("FailureSeverity", "FNiagaraCompileEventSeverity::Display").split("::")[-1]
            if severity not in COMPILE_SEVERITIES:
                raise ConvertError(f"{name}: unknown failure severity {severity!r}")
            add(name, "Plume.OutputTag", "PlumeOutputTagNodeProperties", {
                "editorOnly": bool(props.get("bEditorOnly", False)),
                "emitMessageOnFailure": bool(props.get("bEmitMessageOnFailure", True)),
                "failureSeverity": severity,
                "inputs": [pin_record(pin["name"], pin_type(pin), is_static_pin(pin)) for pin in values]},
                export, defaults or None)
            wire_inputs(name, export)
        elif cls == "NiagaraNodeFunctionCall" and plans[name].get("port"):
            # 데이터 포트 함수 호출(PU8 전에는 컴파일러가 UnsupportedFeature — 06.12.17 Mesh 분기 전례).
            ins = real_pins(export, "in")
            values = [pin for pin in ins if pin_type(pin) != "parameterMap"]
            port_class = ref_name(values[0]["type"].get("object") or "") if values else ""
            if not port_class.startswith(DATA_INTERFACE_PREFIX):
                raise ConvertError(f"{name}: port call without a data interface first pin")
            # UE Signature.FunctionVersion(없으면 0)이다. 0은 쓰지 않는다(지금까지의 원본 그대로 — PUD294).
            version = props["Signature"].get("FunctionVersion", 0)
            if not isinstance(version, int) or isinstance(version, bool) or not 0 <= version < UINT32_LIMIT:
                raise ConvertError(f"{name}: function version {version!r} is not a uint32")
            retyped_pins = {}
            if port_class == "NiagaraDataInterfaceCollisionQuery":
                retyped_pins = collision_query_pins(name, export, props["Signature"]["Name"], version)
            elif port_class in CHANNEL_FUNCTIONS:
                channel_call(name, port_class, props["Signature"]["Name"], version)
            elif port_class == "NiagaraDataInterfaceMousePosition":
                if props["Signature"]["Name"] not in MOUSE_POSITION_FUNCTIONS:
                    raise ConvertError(f"{name}: unknown MousePosition function {props['Signature']['Name']}")
                # UE 함수는 판 0뿐이다(9.23.4 — 다른 판은 결합이 늦게 NotFound로 낼 것을 변환 때 막는다).
                if version != 0:
                    raise ConvertError(f"{name}: MousePosition function version {version} is not 0")

            def port_pin_type(pin):
                return retyped_pins.get((pin["direction"], pin["name"])) or pin_type(pin)
            defaults = {}
            for pin in ins:
                if not linked(pin) and (pin["direction"], pin["name"]) not in retyped_pins:
                    raw = pin_default(pin, pin_type(pin))
                    if raw is None and pin_type(pin) == "PlumeEmitterId":
                        # UE FNiagaraEmitterID 기본값은 ID INDEX_NONE이다(NiagaraTypes.h 198 — 빈 핀은 어느 이미터도
                        # 아니다, 12.15.13). 타입 0(첫 이미터)으로 두지 않는다.
                        raw = struct.pack("<i", -1)
                    if raw is not None:
                        defaults[pin["name"]] = raw
            call = {
                "name": call_names[name], "script": ZERO_GUID, "scriptVersion": ZERO_GUID,
                "function": props["Signature"]["Name"], "portType": rocks_type(port_class),
                "debugState": "NoDebug",
                "inputs": [pin_record(pin_name(name, "in", pin["name"]), port_pin_type(pin)) for pin in ins],
                "outputs": [pin_record(pin_name(name, "out", pin["name"]), port_pin_type(pin))
                            for pin in real_pins(export, "out")]}
            if version:
                call["functionVersion"] = version
            if port_class == "NiagaraDataInterfaceStaticMesh":
                note_static_mesh_call(name, props["Signature"]["Name"], version)
            elif port_class == "NiagaraDataInterfaceSkeletalMesh":
                note_skeletal_mesh_call(name, props["Signature"]["Name"], version)
            specifiers = convert_function_specifiers(props, name, warnings)
            if specifiers and port_class == "NiagaraDataInterfaceDataChannelRead":
                # 채널 변수 타입은 UE 타입 정의 글이라 Plume 타입 이름으로 바꾼다(12.15.13).
                specifiers = [{"key": item["key"], "value": channel_var_type(item["value"], f"{name}.VarType")}
                              if item["key"] == "VarType" else item for item in specifiers]
            if specifiers:
                call["specifiers"] = specifiers
            add(name, "Plume.Call", "PlumeCallNodeProperties", call, export, defaults or None)
            wire_inputs(name, export)
        elif cls == "NiagaraNodeFunctionCall" and plans[name].get("inline"):
            inline_call(name, export)
        elif cls == "NiagaraNodeFunctionCall":
            plan = plans[name]
            callee = callees.find(props["FunctionScript"]["ref"])
            dropped = set(plan.get("drop", ()))
            retype = plan.get("retype", {})
            rematch = plan.get("rematch", {})
            dropped_inputs = {pin for direction, pin in dropped if direction == "in"}
            ins = [pin for pin in real_pins(export, "in") if pin["name"] not in dropped_inputs]
            outs = [pin for pin in real_pins(export, "out") if ("out", pin["name"]) not in dropped]
            for pin in real_pins(export, "in") + real_pins(export, "out"):
                if (pin["direction"], pin["name"]) not in dropped:
                    continue
                if pin["direction"] == "in" and pin_type(pin) == "parameterMap":
                    check_dropped_map(name, pin)
                elif linked(pin):
                    raise ConvertError(f"{name}: dropped {pin['direction']}put {pin['name']!r} is linked")

            def call_type(pin):
                return rematch.get((pin["direction"], pin["name"])) or retype.get(pin["name"]) or pin_type(pin)

            # 전파(UE PropagatedStaticSwitchParameters): 호출 핀 이름 → 이 스크립트 static 이름.
            # PropagatedName이 있으면 그 이름의 static에서 받는다(UE 전파 이름 바꿈 — 6.12.16절 Cone Angle Mode 전례).
            propagated = {}
            for item in props.get("PropagatedStaticSwitchParameters", []):
                inner = item["SwitchParameter"]["name"]
                if inner in dropped_inputs:
                    continue
                propagated[inner] = item.get("PropagatedName") or inner
            defaults = {}
            for pin in ins:
                if linked(pin) or pin["name"] in propagated:
                    continue
                type_name = call_type(pin)
                rocks_name = pin_name(name, "in", pin["name"])
                # 다시 짝지은 핀(UE가 값을 새 핀 기본값으로 되돌림)은 피호출 기본값이다.
                raw = None if ("in", pin["name"]) in rematch else pin_default(pin, pin_type(pin))
                if raw is None and callee["noDefault"].get(rocks_name):
                    # UE 핀의 빈 기본값 문자열은 0 값이다(피호출 기본값이 없는 필수 입력).
                    raw = zero_bytes(type_name)
                if raw is not None:
                    defaults[rocks_name] = raw
            add(name, "Plume.Call", "PlumeCallNodeProperties", {
                "name": call_names[name], "script": callee["asset"], "scriptVersion": callee["version"],
                "function": "", "portType": "", "debugState": "NoDebug",
                "inputs": [pin_record(pin_name(name, "in", pin["name"]), call_type(pin),
                                      pin_name(name, "in", pin["name"]) in callee["statics"]) for pin in ins],
                "outputs": [pin_record(pin_name(name, "out", pin["name"]), call_type(pin)) for pin in outs]},
                export, defaults or None)
            wire_inputs(name, export, skip=set(propagated) | dropped_inputs)
            for parameter, source_static in propagated.items():
                if source_static not in statics:
                    raise ConvertError(f"{name}: propagated {source_static!r} is not a static of this script")
                rocks_name = pin_name(name, "in", parameter)
                if rocks_name not in callee["statics"]:
                    raise ConvertError(f"{name}: propagated pin {rocks_name!r} is not a static of the callee")
                edges.append({"from": [node_id("Static/" + source_static), "Output"], "to": [node_id(name), rocks_name]})
        else:
            raise ConvertError(f"{name}: unsupported node class {cls}")

    for index, (parameter, info) in enumerate(statics.items()):
        nodes.append({"id": node_id("Static/" + parameter), "type": "Plume.Input", "typeVersion": 1,
                      "properties": {"type": "PlumeInputNodeProperties", "value": {
                          "exposed": True, "canAutoBind": False, "hidden": False, "name": parameter,
                          "type": info["type"], "defaultValue": b64(struct.pack("<i", info["default"])),
                          "callSortPriority": info["sort"], "isStatic": True, "usage": "Parameter",
                          "required": True}},
                      "layout": {"x": -400.0, "y": 120.0 * index}})

    # 스크립트 변수(06.12.16절): static이 아니고 기본값 모드가 Value가 아닌 변수만 적는다(빠진 변수는 Value).
    # binding 이름은 Binding 모드일 때만 적는다(UE는 모드를 바꿔도 binding을 지우지 않는다).
    variables = []
    for export in exports:
        if export.get("class") != "NiagaraScriptVariable" or source not in (export.get("outer") or "").split("."):
            continue
        props = export.get("props", {})
        mode = props.get("DefaultMode", "ENiagaraDefaultMode::Value").split("::")[-1]
        variable = props["Variable"]
        # 이름이 None(UE 빈 FName)인 낡은 변수는 어떤 읽기도 닿지 않으므로 버린다(06.12.20 PU4f3d — Solve).
        if props.get("bIsStaticSwitch") or mode == "Value" or variable["name"] == "None":
            continue
        item = {"name": variable["name"], "type": rocks_type(variable["type"]["ClassStructOrEnum"]["ref"]),
                "defaultMode": mode}
        if mode == "Binding":
            # 빈 binding은 Binding 모드만 적는다(컴파일러가 Value로 읽는다 — UE DefaultBinding.IsValid, PUD117).
            binding = (props.get("DefaultBinding") or {}).get("Name", "")
            if binding:
                item["defaultBinding"] = binding
        variables.append(item)

    if static_mesh_pud349:
        # 차이의 내용은 PUD349 한 곳에 둔다. 스크립트마다 한 줄이다(9.20.12).
        warnings.append(f"{spec['path']}: calls functions whose results differ from Unreal by design "
                        f"(Plume PUD349): {', '.join(sorted(static_mesh_pud349))}")
    if skeletal_mesh_pud368:
        # 차이의 내용은 PUD368 한 곳에 둔다. 스크립트마다 한 줄이다(9.21.11).
        warnings.append(f"{spec['path']}: calls functions whose results differ from Unreal by design "
                        f"(Plume PUD368): {', '.join(sorted(skeletal_mesh_pud368))}")
    graph_id = str(uuid.uuid5(NAMESPACE, prefix + "graph"))
    version = {"id": spec["version_id"], "properties": spec["properties"]}
    if variables:
        version["variables"] = variables
    if port_defaults:
        # 키가 없으면 빈 표다(09.11.8 — 키 없는 원본은 전과 출력이 byte로 같다).
        version["portDefaults"] = port_defaults
    document = {
        "format": "rocks.plume-script-source", "formatVersion": 1, "properties": {"role": spec["role"]},
        "version": version,
        "graph": {"format": "rocks.graph-document", "formatVersion": 1, "domain": "Plume", "documentFormatVersion": 1,
                  "mainGraph": graph_id,
                  "graphs": [{"id": graph_id, "role": "Main", "nodes": nodes, "edges": edges, "comments": [],
                              "bookmarks": []}]},
    }
    header = "".join(f"// {line}\n" for line in spec["header"])
    header += f"// Asset id {spec['asset_id']}.\n"
    return header + json.dumps(document, indent=2, ensure_ascii=False) + "\n", len(nodes), len(edges)
