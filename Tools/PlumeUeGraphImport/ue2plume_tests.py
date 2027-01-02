"""Converter tests for ue2plume (Docs/Design/Plume 06.12.20 PU4f3a — PUD117).

Usage: python -I ue2plume_tests.py

Builds small UE graphs as uasset_reader export lists (no UE package needed) and checks the converted source:
static pins (MapGet output through a reroute, Op all-static and partly static), the Select selector type
(stored, unreadable stored → Selector pin, mismatch), Binding variables without a binding name, and
NiagaraNodeOutputTag (properties, input pins in order without AddPin, map pins Source·Dest, literal
defaults, unknown severity), and Op generic numeric pins fed by an enum (PU4f3c — PUD119: a linked pin stays generic
numeric even through a reroute, only the enum literal pin is typed), and the reader's Base text history DevNotes
string (06.12.21 PU4f4a — FortniteMainBranch version 260), and the UE int default parse, UsageSelector and the
SpawnInfo struct zero default (06.12.23 PU4f5b), and the enum default value redirects, function output pins in
Outputs order and duplicate call names (UE IsNumeric suffix, FName number suffix, port call) with Module aliases
through nested calls (06.12.24 PU4f5c — PUD128), and the curve data interface defaults (09.11.9 PU8e2): the reader's
27-byte RichCurveKey (current and legacy inner-tag arrays), omitted tag defaults, curve value rules, class mapping, pin
types, same-name Input nodes, CurveAsset and unmapped subobjects, and the --ue-luts header. Exit code 1 when a check
fails.
"""

import base64
import json
import re
import struct
import sys
import tempfile
import uuid
from pathlib import Path

HERE = Path(__file__).resolve().parent
ENGINE = HERE.parents[1] / "Engine"
sys.path.insert(0, str(HERE))
from ue2plume import (NAMESPACE, ZERO_GUID, Callees, ConvertError, Enums, convert,  # noqa: E402
                      load_rocks_enums, parse_int_default)
import generate_library  # noqa: E402
import ue2plume  # noqa: E402
import uasset_reader  # noqa: E402

FLOAT = "/Script/Niagara.NiagaraFloat"
SPAWN_INFO = "/Script/Niagara.NiagaraSpawnInfo"
MESH_TRI_COORDINATE = "/Script/Niagara.MeshTriCoordinate"
BOOL = "/Script/Niagara.NiagaraBool"
INT = "/Script/Niagara.NiagaraInt32"
VEC3 = "/Script/CoreUObject.Vector3f"
MAP = "/Script/Niagara.NiagaraParameterMap"
NUMERIC = "/Script/Niagara.NiagaraNumeric"
STATE = "/Script/Niagara.ENiagaraExecutionState"
SOURCE = "NiagaraScriptSource_0"
SOURCE_OUTER = "Pkg." + SOURCE
GRAPH_OUTER = SOURCE_OUTER + ".NiagaraGraph_0"
PATH = "Test/Graph"
INPUT = "NiagaraNodeInput_0"
CURVE_DI = "/Script/Niagara.NiagaraDataInterfaceCurve"
VECTOR2_CURVE_DI = "/Script/Niagara.NiagaraDataInterfaceVector2DCurve"
# 포트가 아직 없는 DI(dataPort 막힘 예 — BLOCKED_PORTS 행). 포트 단계마다 바뀌지 않도록 가장 늦은 등급(later —
# 물 모듈 몫)을 쓴다.
UNMAPPED_DI_CLASS = "NiagaraDataInterfaceWater"
UNMAPPED_DI = f"/Script/Niagara.{UNMAPPED_DI_CLASS}"
# 대응도 BLOCKED_PORTS 행도 없는 DI다(ConvertError — 조용한 대체 금지).
UNKNOWN_DI = "/Script/Niagara.NiagaraDataInterfaceUnknownForTests"
# 9.4절 등급 A UE DI class다(PU8 끝 — 모두 대응이 있어야 한다).
TIER_A_DATA_INTERFACES = (
    "NiagaraDataInterfaceCurve", "NiagaraDataInterfaceVectorCurve", "NiagaraDataInterfaceVector2DCurve",
    "NiagaraDataInterfaceVector4Curve", "NiagaraDataInterfaceColorCurve", "NiagaraDataInterfaceCurlNoise",
    "NiagaraDataInterfaceArrayFloat", "NiagaraDataInterfaceArrayFloat2", "NiagaraDataInterfaceArrayFloat3",
    "NiagaraDataInterfaceArrayFloat4", "NiagaraDataInterfaceArrayPosition", "NiagaraDataInterfaceArrayColor",
    "NiagaraDataInterfaceArrayQuat", "NiagaraDataInterfaceArrayMatrix", "NiagaraDataInterfaceArrayInt32",
    "NiagaraDataInterfaceArrayUInt8", "NiagaraDataInterfaceArrayBool", "NiagaraDataInterfaceArrayNiagaraID",
    "NiagaraDataInterfaceCamera", "NiagaraDataInterfaceEmitterProperties", "NiagaraDataInterfaceSpriteRendererInfo",
    "NiagaraDataInterfaceMeshRendererInfo", "NiagaraDataInterfaceStaticMesh", "NiagaraDataInterfaceSkeletalMesh",
    "NiagaraDataInterfaceCollisionQuery", "NiagaraDataInterfaceParticleRead", "NiagaraDataInterfaceExport",
    "NiagaraDataInterfaceDebugDraw")
CURL_NOISE_DI = "/Script/Niagara.NiagaraDataInterfaceCurlNoise"
EMITTER_PROPERTIES_DI = "/Script/Niagara.NiagaraDataInterfaceEmitterProperties"
EMITTER_BINDING = "NiagaraDataInterfaceEmitterBinding"
SPRITE_RENDERER_INFO = "NiagaraDataInterfaceSpriteRendererInfo"
MESH_RENDERER_INFO = "NiagaraDataInterfaceMeshRendererInfo"
SPRITE_RENDERER_INFO_DI = f"/Script/Niagara.{SPRITE_RENDERER_INFO}"
MESH_RENDERER_INFO_DI = f"/Script/Niagara.{MESH_RENDERER_INFO}"
RENDERER_PATH = "NiagaraSystem_0.NiagaraSpriteRendererProperties_0"
CURL_GOLDEN_HEADER = HERE.parent.parent / "Engine/Source/Runtime/Plume/Tests/PlumeCurlNoiseGoldens.h"
DEBUG_DRAW_GOLDEN_HEADER = HERE.parent.parent / "Engine/Source/Runtime/EnginePlume/Tests/PlumeDebugDrawGoldens.h"
UINT32_MAX = 0xFFFFFFFF
# UE MAX_flt(FRealCurve 기본 DefaultValue)다.
UE_MAX_FLT = struct.unpack("<f", struct.pack("<I", 0x7F7FFFFF))[0]
# UE5 판: 옛 태그(PROPERTY_TAG_EXTENSION 전 — struct 배열에 inner 태그)와 지금 태그(COMPLETE_TYPE_NAME).
UE5_LEGACY_TAGS = 1009
UE5_COMPLETE_TAGS = 1012
# UE 키 enum 번호(RichCurve.h·RealCurve.h).
RCIM_LINEAR, RCIM_CUBIC, RCIM_NONE = 0, 2, 3
RCTM_AUTO, RCTM_USER, RCTM_NONE, RCTM_SMART_AUTO = 0, 1, 3, 4
RCTWM_NONE, RCTWM_BOTH = 0, 3
# 커브 포트 공통 칸(CurvePortBase — 09.11.2, lut 빼고) 차례다.
CURVE_COMMON_FIELDS = ["useLut", "optimizeLut", "overrideOptimizeThreshold", "optimizeThreshold", "exposeCurve",
                       "exposedName"]
REROUTE = "NiagaraNodeReroute_0"


def pin(name, direction, ref, category="Type", links=(), default="", persistent=None):
    return {"id": f"{name}/{direction}/{persistent or ''}", "name": name, "direction": direction,
            "type": {"category": category, "object": ref}, "default": default,
            "links": [{"label": label} for label in links], "persistent": persistent or f"{name}/{direction}"}


def node(cls, name, pins, props=None):
    return {"class": cls, "name": name, "outer": GRAPH_OUTER, "props": props or {}, "pins": pins}


def type_ref(ref):
    return {"ClassStructOrEnum": {"ref": ref}}


def map_input():
    return node("NiagaraNodeInput", INPUT, [pin("InputMap", "out", MAP)],
                {"Input": {"name": "InputMap", "type": type_ref(MAP)}, "Usage": "ENiagaraInputNodeUsage::Parameter"})


def variable(name, mode, binding):
    return {"class": "NiagaraScriptVariable", "name": f"Variable/{name}", "outer": GRAPH_OUTER,
            "props": {"Variable": {"name": name, "type": type_ref(FLOAT)}, "DefaultMode": f"ENiagaraDefaultMode::{mode}",
                      "DefaultBinding": {"Name": binding}}}


def ue_script_package(versions=None, source="NiagaraScriptSource_0"):
    """A UE callee package: no versioning (versions None) or (guid, source) pairs with the first one exposed."""
    if versions is None:
        props = {"bVersioningEnabled": False, "VersionData": [{"Version": {"VersionGuid": "0" * 32},
                                                              "Source": {"ref": f"X.{source}"}}]}
    else:
        props = {"bVersioningEnabled": True, "ExposedVersion": versions[0][0],
                 "VersionData": [{"Version": {"VersionGuid": guid}, "Source": {"ref": f"X.{name}"}}
                                 for guid, name in versions]}
    return [{"class": "NiagaraScript", "name": "X", "props": props}]


def run(nodes, extra=(), role="Module", ue_callees=None):
    """Converts nodes. Callees without a package in ue_callees get an unversioned UE package."""
    graph = {"class": "NiagaraGraph", "name": "NiagaraGraph_0", "outer": SOURCE_OUTER,
             "props": {"Nodes": [{"ref": f"{GRAPH_OUTER}.{item['name']}"} for item in nodes]}}
    callees = dict(ue_callees or {})
    for item in nodes:
        ref = ((item.get("props") or {}).get("FunctionScript") or {}).get("ref")
        if ref:
            callees.setdefault(ue2plume.ref_name_path(ref), ue_script_package())
    text, _, _ = convert({"engine": ENGINE, "content": None, "ue_exports": [graph, *nodes, *extra], "source": SOURCE,
                          "path": PATH, "role": role, "asset_id": ZERO_GUID, "version_id": ZERO_GUID,
                          "properties": {}, "header": [], "ue_callees": callees})
    return json.loads("".join(line for line in text.splitlines(True) if not line.startswith("//")))


def node_id(name):
    return str(uuid.uuid5(NAMESPACE, f"{PATH}/{name}"))


def find(document, name):
    return next(item for item in document["graph"]["graphs"][0]["nodes"] if item["id"] == node_id(name))


def edges(document):
    return [(tuple(edge["from"]), tuple(edge["to"])) for edge in document["graph"]["graphs"][0]["edges"]]


def raises(nodes, text, extra=(), role="Module", ue_callees=None):
    try:
        run(nodes, extra, role, ue_callees)
    except ConvertError as error:
        return text in str(error)
    return False


def output_tag(props, extra_pins=()):
    return node("NiagaraNodeOutputTag", "Tag", [
        pin("ParameterMap", "in", MAP, links=[f"{INPUT}.InputMap"]),
        pin("Flag", "in", BOOL, "StaticType", links=[f"{REROUTE}.OutputPin"]),
        pin("Speed", "in", FLOAT, default="2.5"),
        *extra_pins,
        pin("Add", "in", "", "Misc"),
        pin("ParameterMap", "out", MAP)], props)


def tag_graph(props):
    get = node("NiagaraNodeParameterMapGet", "Get", [
        pin("Source", "in", MAP, links=[f"{INPUT}.InputMap"]),
        pin("None", "in", BOOL, "StaticType", default="false", persistent="Default"),
        pin("Module.Flag", "out", BOOL, "StaticType", persistent="Flag")],
        {"PinOutputToPinDefaultPersistentId": [["Flag", "Default"]]})
    reroute = node("NiagaraNodeReroute", REROUTE, [
        pin("InputPin", "in", BOOL, "StaticType", links=["Get.Module.Flag"]),
        pin("OutputPin", "out", BOOL, "StaticType")])
    output = node("NiagaraNodeOutput", "Out", [pin("ParameterMap", "in", MAP, links=["Tag.ParameterMap"])],
                  {"Outputs": [], "ScriptType": "ENiagaraScriptUsage::Module"})
    return [map_input(), get, reroute, output_tag(props), output]


def test_output_tag():
    document = run(tag_graph({"bEditorOnly": True, "FailureSeverity": "FNiagaraCompileEventSeverity::Warning"}))
    tag = find(document, "Tag")
    value = tag["properties"]["value"]
    checks = [
        tag["type"] == "Plume.OutputTag",
        tag["properties"]["type"] == "PlumeOutputTagNodeProperties",
        value["editorOnly"] is True,
        value["emitMessageOnFailure"] is True,
        value["failureSeverity"] == "Warning",
        value["inputs"] == [{"name": "Flag", "type": "bool", "isStatic": True},
                            {"name": "Speed", "type": "float", "isStatic": False}],
        set(tag["inputDefaults"]) == {"Speed"},
        tag["inputDefaults"]["Speed"]["value"]["value"] == base64.b64encode(struct.pack("<f", 2.5)).decode("ascii"),
        ((node_id(INPUT), "Output"), (node_id("Tag"), "Source")) in edges(document),
        ((node_id("Tag"), "Dest"), (node_id("Out"), "Source")) in edges(document),
        # static MapGet 출력은 reroute를 지나 static 태그 핀으로 간다(reroute는 간선이 지나간다).
        ((node_id("Get"), "Module.Flag"), (node_id("Tag"), "Flag")) in edges(document),
        find(document, "Get")["properties"]["value"]["outputs"] == [
            {"name": "Module.Flag", "type": "bool", "isStatic": True}],
    ]
    # UE 기본값(bEditorOnly 거짓·bEmitMessageOnFailure 참·Display)과 꺼진 메시지.
    defaults = find(run(tag_graph({})), "Tag")["properties"]["value"]
    quiet = find(run(tag_graph({"bEmitMessageOnFailure": False})), "Tag")["properties"]["value"]
    checks += [defaults["editorOnly"] is False, defaults["emitMessageOnFailure"] is True,
               defaults["failureSeverity"] == "Display", quiet["emitMessageOnFailure"] is False]
    checks.append(raises(tag_graph({"FailureSeverity": "FNiagaraCompileEventSeverity::Fatal"}),
                         "unknown failure severity"))
    return all(checks)


def test_output_tag_map_pins():
    # 맵 입력·출력은 하나씩이어야 한다.
    nodes = tag_graph({})
    nodes[3] = output_tag({}, [pin("Second", "in", MAP)])
    return raises(nodes, "output tag has 2 in map pins")


def op_node(b_category):
    return node("NiagaraNodeOp", "Or", [
        pin("A", "in", BOOL, "StaticType"), pin("B", "in", BOOL, b_category),
        pin("Result", "out", BOOL, "StaticType")], {"OpName": "Boolean::LogicOr"})


def test_op_static():
    # 모두 static인 Op는 그대로 옮긴다(Rocks static 접기), 일부만 static이면 ConvertError다.
    document = run([op_node("StaticType")])
    converted = find(document, "Or")["properties"]["value"]
    return converted["op"] == "Boolean::LogicOr" and raises([op_node("Type")], "mixes static and non-static pins")


def select_node(stored, selector_pin):
    pins = [pin("Selector", "in", selector_pin)] if selector_pin else []
    props = {"NumOptionsPerVariable": 2, "OutputVars": [{"name": "Value", "type": type_ref(FLOAT)}]}
    if stored is not None:
        props["SelectorPinType"] = stored
    return node("NiagaraNodeSelect", "Select", pins + [pin("Value", "out", FLOAT)], props)


def selector_type(stored, selector_pin):
    return find(run([select_node(stored, selector_pin)]), "Select")["properties"]["value"]["selectorType"]


def test_select_selector():
    unreadable = {"raw": "00", "error": "native serialization"}
    return (selector_type(unreadable, INT) == "int"
            and selector_type(type_ref(BOOL), BOOL) == "bool"
            and selector_type(type_ref(INT), None) == "int"
            and raises([select_node(type_ref(BOOL), INT)], "selector type bool but Selector pin int")
            and raises([select_node(unreadable, None)], "select without a selector type"))


def test_empty_binding():
    # 빈 binding은 Binding 모드만 적고, 이름 있는 binding은 그대로다.
    # 이름이 None인 낡은 변수는 버린다.
    document = run([map_input()], [variable("Particles.Mass", "Binding", ""),
                                   variable("None", "FailIfPreviouslyNotSet", ""),
                                   variable("Particles.RotationalInertia", "Binding", "Particles.Mass")])
    return document["version"]["variables"] == [
        {"name": "Particles.Mass", "type": "float", "defaultMode": "Binding"},
        {"name": "Particles.RotationalInertia", "type": "float", "defaultMode": "Binding",
         "defaultBinding": "Particles.Mass"}]


def enum_compare_graph():
    get = node("NiagaraNodeParameterMapGet", "Get", [
        pin("Source", "in", MAP, links=[f"{INPUT}.InputMap"]),
        pin("None", "in", STATE, "Enum", default="Active", persistent="StateDefault"),
        pin("None", "in", FLOAT, default="0.0", persistent="AgeDefault"),
        pin("Emitter.ExecutionState", "out", STATE, "Enum", persistent="State"),
        pin("Particles.Age", "out", FLOAT, persistent="Age")],
        {"PinOutputToPinDefaultPersistentId": [["State", "StateDefault"], ["Age", "AgeDefault"]]})
    reroute = node("NiagaraNodeReroute", REROUTE, [
        pin("InputPin", "in", STATE, "Enum", links=["Get.Emitter.ExecutionState"]),
        pin("OutputPin", "out", STATE, "Enum")])
    state = node("NiagaraNodeOp", "State", [
        pin("A", "in", NUMERIC, links=[f"{REROUTE}.OutputPin"]),
        pin("B", "in", STATE, "Enum", default="Active"),
        pin("Result", "out", BOOL)], {"OpName": "Numeric::CmpNEQ"})
    age = node("NiagaraNodeOp", "Age", [
        pin("A", "in", NUMERIC, links=["Get.Particles.Age"]),
        pin("B", "in", FLOAT, default="1.0"),
        pin("Result", "out", BOOL)], {"OpName": "Numeric::CmpNEQ"})
    return [map_input(), get, reroute, state, age]


def test_op_enum_numeric_input():
    # 연결된 일반 수치 핀은 근원이 enum이어도(reroute를 지나도) UE처럼 일반 수치로 두고 근원에 바로 잇는다.
    # B 리터럴만 저장 타입(enum·float)이다(06.12.20 PUD119).
    document = run(enum_compare_graph())
    state_types = find(document, "State")["properties"]["value"]["pinTypes"]
    age_types = find(document, "Age")["properties"]["value"]["pinTypes"]
    state_edge = ((node_id("Get"), "Emitter.ExecutionState"), (node_id("State"), "A"))
    return ([(item["name"], item["type"]) for item in state_types] == [("B", "PlumeExecutionState")]
            and [(item["name"], item["type"]) for item in age_types] == [("B", "float")]
            and state_edge in edges(document))


def switch_node(expose, parameter):
    props = {"SwitchTypeData": {"bExposeAsPin": expose}, "NumOptionsPerVariable": 2,
             "OutputVars": [{"name": "NiagaraParameterMap", "type": type_ref(MAP)}]}
    if parameter:
        props["InputParameterName"] = parameter
    pins = [pin("Selector", "in", BOOL, "StaticType")] if expose else []
    return node("NiagaraNodeStaticSwitch", "Switch", pins + [pin("NiagaraParameterMap", "out", MAP)], props)


def test_static_switch_exposed_selector():
    # 핀으로 정하는 switch(UE IsSetByPin)는 이름 없이 받고, 이름도 핀도 상수도 없으면 ConvertError다
    # (06.12.20 PU4f3d — Solve 끌림 오프셋).
    exposed = find(run([switch_node(True, "")]), "Switch")["properties"]["value"]
    named = find(run([switch_node(False, "Flag")]), "Switch")["properties"]["value"]
    return (exposed["exposeAsPin"] and exposed["inputParameter"] == ""
            and not named["exposeAsPin"] and named["inputParameter"] == "Flag"
            and raises([switch_node(False, "")], "static switch without a parameter name, a switch constant or a pin"))


def fstring_bytes(text):
    raw = text.encode("latin-1") + b"\0"
    return struct.pack("<i", len(raw)) + raw


def base_text_bytes(dev_notes):
    # FText: Flags, HistoryType 0(Base), Namespace·Key·SourceString, 그 뒤 DevNotes(버전 260 이상), 끝 표시 정수.
    data = struct.pack("<Ib", 0, 0) + fstring_bytes("") + fstring_bytes("BE1A5FBE40A5F8EAD1C25084964073AF")
    data += fstring_bytes("NiagaraFloat")
    if dev_notes is not None:
        data += fstring_bytes(dev_notes)
    return data + struct.pack("<i", -1)


def test_text_dev_notes():
    # Base history FText는 FortniteMainBranch 260 이상에서 DevNotes 문자열이 뒤따른다(06.12.21 PU4f4 — 읽지 않으면
    # 뒤 pin 필드가 어긋나 SubUV Animation 노드 71개의 pin을 잃었다). 260 미만 꼴은 DevNotes 없이 읽는다.
    from uasset_reader import Reader
    with_notes = Reader(base_text_bytes("note"), text_dev_notes=True)
    text = with_notes.ftext()
    without_notes = Reader(base_text_bytes(None))
    old = without_notes.ftext()
    return (text["text"] == "NiagaraFloat" and text["devNotes"] == "note" and with_notes.i32() == -1
            and old["text"] == "NiagaraFloat" and "devNotes" not in old and without_notes.i32() == -1)


def int_default_fails(text):
    try:
        parse_int_default(text)
    except ConvertError:
        return True
    return False


# UE FLexTryParseStringTest(Core StringTest.cpp)의 int32 경우를 그대로 옮긴 것이다: 성공하는 글과 값, 실패하는 글.
UE_INT_PARSED = (
    ("1", 1), ("1.0", 1), ("3.1", 3), ("0.5", 0), ("1.", 1), ("0", 0), ("0.0", 0), ("0.", 0), ("1.0e+10", 1),
    ("6.0e-10", 6), ("0.0e+10", 0), ("0.0e-10", 0), ("3e+10", 3), ("4e-10", 4), ("   2.5   ", 2), ("\t3.0\t", 3),
    ("4.0   \t", 4), ("\r\n5.25", 5), (" 6 . 2 ", 6), (" 56 . 2 ", 56), (" 5 6 . 2 ", 5))
UE_INT_FAILED = (".0", "inf", "nan", "nan(ind)", "nananananananana", "nan(ind)!", "infinity", ".", "")


def test_int_default():
    # UE LexTryParseString(int32)처럼 Atoi로 읽는다(Spawn Rate의 "0.000000" — 06.12.23 PU4f5b). 0 결과는 앞 부호·공백
    # 뒤 '.'·공백 앞에 '0'이 있어야 성공이다. 공백은 C iswspace 여섯 글자(\v·\f 포함)이고 숫자는 ASCII만이다. UE가
    # 실패로 보는 글과 int 범위 밖은 ConvertError다.
    return (all(parse_int_default(text) == value for text, value in UE_INT_PARSED)
            and all(int_default_fails(text) for text in UE_INT_FAILED)
            and parse_int_default("0.000000") == 0 and parse_int_default(" -7") == -7
            and parse_int_default("+0") == 0 and parse_int_default("-0") == 0 and parse_int_default("12abc") == 12
            and parse_int_default("\v0") == 0 and parse_int_default("\f7") == 7
            and parse_int_default("2147483647") == 2147483647
            and all(int_default_fails(text) for text in (
                "abc", ".5", "-", "\u0660", "2147483648", "-2147483649")))


def usage_selector(info_default="", ref=SPAWN_INFO):
    props = {"OutputVars": [{"name": "Info", "type": type_ref(ref)}]}
    pins = [pin("Info if Particle", "in", ref, "Struct", default=info_default),
            pin("Info if Emitter", "in", ref, "Struct"), pin("Info if System", "in", ref, "Struct"),
            pin("Info", "out", ref, "Struct")]
    return node("NiagaraNodeUsageSelector", "Usage", pins, props)


def test_usage_selector_struct():
    # UsageSelector는 Plume.UsageSelect로 옮기고, 연결 없는 SpawnInfo 핀의 빈 기본값은 구조체 크기(16 byte)의 0이다
    # (06.12.23 PU4f5b). 구조체 핀 기본값 글은 꼴이 정해지지 않아 ConvertError다.
    selector = find(run([usage_selector()]), "Usage")
    defaults = selector["inputDefaults"]
    zero = base64.b64encode(b"\0" * 16).decode("ascii")
    return (selector["type"] == "Plume.UsageSelect"
            and selector["properties"]["value"]["outputs"] == [
                {"name": "Info", "type": "PlumeSpawnInfo", "isStatic": False}]
            and set(defaults) == {"Info if Particle", "Info if Emitter", "Info if System"}
            and all(item["value"]["value"] == zero for item in defaults.values())
            and raises([usage_selector("(Count=1)")], "struct default '(Count=1)' for PlumeSpawnInfo"))


def test_mesh_tri_coordinate_struct():
    # UE FMeshTriCoordinate는 PlumeMeshTriCoordinate(Tri int·BaryCoord vec3 — 16 byte)로 옮기고, 빈 기본값은
    # 0이다(UE C++ 생성자의 Tri −1은 옮기지 않는다 — 09.20.8 PU8g3a). 기본값 글은 ConvertError다.
    selector = find(run([usage_selector(ref=MESH_TRI_COORDINATE)]), "Usage")
    zero = base64.b64encode(b"\0" * 16).decode("ascii")
    return (selector["properties"]["value"]["outputs"] == [
                {"name": "Info", "type": "PlumeMeshTriCoordinate", "isStatic": False}]
            and all(item["value"]["value"] == zero for item in selector["inputDefaults"].values())
            and raises([usage_selector("(Tri=-1)", MESH_TRI_COORDINATE)],
                       "struct default '(Tri=-1)' for PlumeMeshTriCoordinate"))


MANAGEMENT = "/Script/Niagara.ENiagaraExecutionStateManagement"
COORDINATE_SPACE = "/Script/Niagara.ENiagaraCoordinateSpace"


def enum_value_fails(enums, ref, text):
    try:
        enums.value(ref, text)
    except ConvertError:
        return True
    return False


def test_enum_value_redirect():
    # C++로 옮긴 옛 콘텐츠 enum의 기본값 'NewEnumeratorN'은 DefaultNiagara.ini ValueChanges 표로 바꾼 뒤 찾는다
    # (06.12.24 PU4f5c — PUD126). C++ 항목 이름은 그대로 찾는다. 표에 없는 이름과, 표에 있지만 Rocks 항목에 없는
    # 'NewEnumerator3'(CoordinateSpace Max)은 ConvertError다. clang-format이 값을 다음 줄로 넘긴 등록 항목도 읽는다
    # (Management 표의 긴 항목).
    enums = Enums(None, ENGINE)
    management = load_rocks_enums(ENGINE)["PlumeExecutionStateManagement"]
    return (enums.value(MANAGEMENT, "NewEnumerator1") == 1 and enums.value(MANAGEMENT, "NewEnumerator4") == 4
            and enums.value(MANAGEMENT, "KillImmediately") == 3
            and enums.value(COORDINATE_SPACE, "NewEnumerator1") == 1
            and enum_value_fails(enums, MANAGEMENT, "NewEnumerator9")
            and enum_value_fails(enums, COORDINATE_SPACE, "NewEnumerator3")
            and management == {0: "Awaken", 1: "SleepAndLetParticlesFinish", 2: "SleepAndClearParticles",
                               3: "KillImmediately", 4: "KillAfterParticlesFinish"})


def function_output(pin_names, variables):
    pins = [pin(name, "in", MAP, links=[f"{INPUT}.InputMap"]) for name in pin_names]
    return node("NiagaraNodeOutput", "Out", pins, {
        "Outputs": [{"name": name, "type": type_ref(MAP)} for name in variables],
        "ScriptType": "ENiagaraScriptUsage::Function"})


def test_function_output_pins():
    # 함수 출력 노드 핀은 차례로 Outputs 이름이다(UE Translator->Output — 배포 EmitterChangeState의 핀은 옛 이름
    # "Source", 변수는 "OutputMap", 06.12.24 PUD128). 동적 입력도 같다(PUD389 — PlumeSchema UsesOutputList). 모듈 출력
    # 맵 핀은 Source다. 핀·변수 수가 다르면 ConvertError다.
    function = run([map_input(), function_output(["Source"], ["OutputMap"])], role="Function")
    dynamic = run([map_input(), function_output(["Source"], ["OutputMap"])], role="DynamicInput")
    module_output = node("NiagaraNodeOutput", "Out", [pin("ParameterMap", "in", MAP, links=[f"{INPUT}.InputMap"])],
                         {"Outputs": [], "ScriptType": "ENiagaraScriptUsage::Module"})
    module = run([map_input(), module_output])
    output = find(function, "Out")["properties"]["value"]["outputs"]
    return (edges(function) == [((node_id(INPUT), "Output"), (node_id("Out"), "OutputMap"))]
            and [item["name"] for item in output] == ["OutputMap"]
            and edges(dynamic) == edges(function)
            and [item["name"] for item in find(dynamic, "Out")["properties"]["value"]["outputs"]] == ["OutputMap"]
            and edges(module) == [((node_id(INPUT), "Output"), (node_id("Out"), "Source"))]
            and raises([map_input(), function_output(["Source"], ["OutputMap", "Other"])],
                       "1 output pins for 2 outputs", role="Function"))


CHANGE_STATE = "/Niagara/Functions/Emitter/EmitterChangeState.EmitterChangeState"
EMITTER_STATE = "/Niagara/Modules/Emitter/EmitterState.EmitterState"


def map_call(name, display, script, source, map_out=True):
    pins = [pin("InputMap", "in", MAP, links=[source])] + ([pin("OutputMap", "out", MAP)] if map_out else [])
    return node("NiagaraNodeFunctionCall", name, pins, {"FunctionDisplayName": display, "FunctionScript": {"ref": script}})


def call_chain(displays, script=CHANGE_STATE, write=None):
    """Input → calls (one per display name) → optional MapSet writing `write` → module output. Module callees
    (no map output) all read the input map and the output reads it too."""
    nodes = [map_input()]
    source = f"{INPUT}.InputMap"
    chained = script == CHANGE_STATE
    for index, display in enumerate(displays):
        nodes.append(map_call(f"Call{index}", display, script, source, chained))
        if chained:
            source = f"Call{index}.OutputMap"
    if write:
        nodes.append(node("NiagaraNodeParameterMapSet", "Set", [
            pin("Source", "in", MAP, links=[source]), pin(write, "in", INT, default="0"),
            pin("Dest", "out", MAP)]))
        source = "Set.Dest"
    nodes.append(node("NiagaraNodeOutput", "Out", [pin("ParameterMap", "in", MAP, links=[source])],
                      {"Outputs": [], "ScriptType": "ENiagaraScriptUsage::Module"}))
    return nodes


def call_names(document):
    return [item["properties"]["value"]["name"] for item in document["graph"]["graphs"][0]["nodes"]
            if item["type"] == "Plume.Call"]


def test_duplicate_call_names():
    # 같은 그래프의 같은 이름 호출(대소문자 무시)은 처음 것을 두고 뒤 것을 UE GetUniqueName처럼 바꾼다: 세 자리
    # 접미를 뗀 이름부터 001, 002, … 가운데 원래 이름·앞서 준 이름과 겹치지 않는 첫 이름(06.12.24 PUD128 — 배포
    # EmitterState의 EmitterChangeState·EmitterChangeState002 둘씩). 피호출이 Module 별칭을 쓰거나(EmitterState)
    # 그래프 맵 이름에 그 마디가 있으면 ConvertError다.
    renamed = call_names(run(call_chain(["Change", "Change002", "change", "Change002", "Change001"])))
    return (renamed == ["Change", "Change002", "change003", "Change004", "Change001"]
            and call_names(run(call_chain(["Change", "Other"]))) == ["Change", "Other"]
            and raises(call_chain(["State", "State"], EMITTER_STATE), "callee uses Module aliases")
            and raises(call_chain(["Change", "Change"], write="Local.Change.Value"), "a map name uses it")
            and call_names(run(call_chain(["Change", "Other"], write="Local.Change.Value"))) == ["Change", "Other"]
            # 포트 호출은 이름을 바꾸지 않고 이름 겹침 판단에도 들지 않는다(09.21.14 PUD388): 포트 뒤 같은 이름
            # 스크립트 호출은 그대로, 스크립트 호출끼리는 지금처럼 바꾼다.
            and call_names(run(*port_duplicate())) == ["Change", "Change"]
            and call_names(run(*port_duplicate(port=1))) == ["Change", "Change"]
            and call_names(run(*port_duplicate(["Change", "Change", "Change"]))) == ["Change", "Change", "Change001"]
            # UE IsNumeric: 부호·소수점 하나도 숫자다("-12" 접미를 떼면 X).
            and call_names(run(call_chain(["X-12", "X-12"]))) == ["X-12", "X"]
            # UE는 FName 숫자 접미(_1)를 떼고 비교한다 — 바꿔야 하면 ConvertError, 겹치지 않으면 그대로.
            and raises(call_chain(["Change_1", "change_1"]), "UE name number suffix")
            and call_names(run(call_chain(["Change_1", "Change_01"]))) == ["Change_1", "Change_01"])


PORT_ARRAY_INPUT = "NiagaraNodeInput_Array"


def port_duplicate(displays=("Change", "Change"), port=2):
    """(nodes, extra) of call_chain with call `port` (node index) an exec port call (no FunctionScript, an array
    port pin first, map pins with the exec flag)."""
    ref = array_di("NiagaraDataInterfaceArrayFloat")
    nodes = call_chain(list(displays))
    nodes[port]["props"]["FunctionScript"] = {}
    nodes[port]["props"]["Signature"] = {"Name": "Length", "bRequiresExecPin": True}
    nodes[port]["pins"].insert(0, pin("Array", "in", ref, links=[f"{PORT_ARRAY_INPUT}.Array"]))
    nodes.insert(0, curve_input(PORT_ARRAY_INPUT, "Di", ref, "Array"))
    return nodes, [curve_di(PORT_ARRAY_INPUT, "Di", {}, "NiagaraDataInterfaceArrayFloat")]


def test_port_call_map_pins():
    # exec 포트 호출(09.15.7 PU8f4)의 맵 핀은 Source·Dest로 바뀌고, 맵 핀이 있는데 UE 서명이 exec 핀을 쓰지 않으면
    # ConvertError다(순수 포트 호출에는 맵 핀이 없다).
    nodes = call_chain(["Change", "Other"])
    nodes[2]["props"]["FunctionScript"] = {}
    return raises(nodes, "port call has a map pin but no exec pin flag")


def callee_source(asset, nodes):
    body = {"version": {"id": ZERO_GUID}, "graph": {"graphs": [{"nodes": nodes}]}}
    return f"// Test callee.\n// Asset id {asset}.\n{json.dumps(body)}\n"


def callee_node(kind, value):
    return {"type": kind, "properties": {"value": value}}


def nested_module_alias(inner_name, self_call=False, port_call=False):
    """Callees.find of Outer, which calls Inner (MapGet inner_name), with self_call itself and with port_call a port
    function (script id zero — no source to follow)."""
    outer_asset, inner_asset = str(uuid.uuid5(NAMESPACE, "outer")), str(uuid.uuid5(NAMESPACE, "inner"))
    with tempfile.TemporaryDirectory() as engine:
        root = Path(engine) / "SourceArt" / "Plume" / "Test"
        root.mkdir(parents=True)
        calls = [callee_node("Plume.Call", {"script": inner_asset})]
        if self_call:
            calls.insert(0, callee_node("Plume.Call", {"script": outer_asset}))
        if port_call:
            calls.insert(0, callee_node("Plume.Call", {"script": ZERO_GUID, "function": "GetX"}))
        (root / "Outer.rplumescript").write_bytes(callee_source(outer_asset, calls).encode("utf-8"))
        inner = [callee_node("Plume.MapGet", {"inputs": [], "outputs": [{"name": inner_name}]})]
        (root / "Inner.rplumescript").write_bytes(callee_source(inner_asset, inner).encode("utf-8"))
        return Callees(engine).find("/Niagara/Test/Outer.Outer")["moduleAlias"]


def test_nested_module_alias():
    # UE 별칭은 호출 스택 전체를 잇는다(BuildCurrentAliases — Outer.Call.Inner.X): 피호출 안 호출이 Module 별칭을
    # 쓰면 피호출도 쓰는 것으로 본다(자기 호출은 한 번만 따라간다 — 06.12.24 PUD128). 포트 호출(스크립트 id 0·함수
    # 이름)은 열 틀이 없어 따라가지 않는다(09.21.14 PU8g4f).
    return (nested_module_alias("Module.X") and not nested_module_alias("Local.X")
            and not nested_module_alias("Local.X", self_call=True)
            and nested_module_alias("Module.X", port_call=True)
            and not nested_module_alias("Local.X", port_call=True))


# ---- 커브 DI 기본값(09.11.9 PU8e2) ----

def rich_key(time, value, interp=RCIM_LINEAR, tangent=RCTM_AUTO, weight=RCTWM_NONE, tangents=(0.0, 0.0, 0.0, 0.0)):
    return {"interpMode": interp, "tangentMode": tangent, "tangentWeightMode": weight, "time": time, "value": value,
            "arriveTangent": tangents[0], "arriveTangentWeight": tangents[1], "leaveTangent": tangents[2],
            "leaveTangentWeight": tangents[3]}


def rocks_key(time, value, interp="Linear", tangent="Auto", weight="None", tangents=(0.0, 0.0, 0.0, 0.0)):
    return {"time": time, "value": value, "interp": interp, "tangentMode": tangent, "tangentWeight": weight,
            "arriveTangent": tangents[0], "arriveTangentWeight": tangents[1], "leaveTangent": tangents[2],
            "leaveTangentWeight": tangents[3]}


def rich_curve(keys=None, **fields):
    curve = {"_struct": "RichCurve", **fields}
    if keys is not None:
        curve["Keys"] = keys
    return curve


def curve_input(name, di_name, ref=CURVE_DI, input_name="Curve"):
    props = {"Input": {"name": input_name, "type": type_ref(ref)}, "Usage": "ENiagaraInputNodeUsage::Parameter"}
    if di_name is not None:
        props["DataInterface"] = {"ref": f"{GRAPH_OUTER}.{name}.{di_name}"}
    return node("NiagaraNodeInput", name, [pin(input_name, "out", ref)], props)


def curve_di(input_node, di_name, props, cls="NiagaraDataInterfaceCurve"):
    return {"class": cls, "name": di_name, "outer": f"{GRAPH_OUTER}.{input_node}", "props": props}


def curve_graph(props, cls="NiagaraDataInterfaceCurve", ref=CURVE_DI):
    """Input 노드 하나와 그 DI 하위 객체(props)의 변환 결과(document, warnings, ue_luts)."""
    warnings, luts = [], []
    nodes = [curve_input(INPUT, "Di", ref)]
    graph = {"class": "NiagaraGraph", "name": "NiagaraGraph_0", "outer": SOURCE_OUTER,
             "props": {"Nodes": [{"ref": f"{GRAPH_OUTER}.{item['name']}"} for item in nodes]}}
    text, _, _ = convert({"engine": ENGINE, "content": None, "ue_exports": [graph, *nodes, curve_di(INPUT, "Di", props, cls)],
                          "source": SOURCE, "path": PATH, "role": "Module", "asset_id": ZERO_GUID,
                          "version_id": ZERO_GUID, "properties": {}, "header": [], "warnings": warnings,
                          "ue_luts": luts})
    document = json.loads("".join(line for line in text.splitlines(True) if not line.startswith("//")))
    return document, warnings, luts


def curve_fails(props, text, cls="NiagaraDataInterfaceCurve", ref=CURVE_DI):
    try:
        curve_graph(props, cls, ref)
    except ConvertError as error:
        return text in str(error)
    return False


def fname_bytes(names, text, number=0):
    return struct.pack("<ii", names.index(text), number)


def key_bytes(key):
    return struct.pack("<BBB6f", key["interpMode"], key["tangentMode"], key["tangentWeightMode"], key["time"],
                       key["value"], key["arriveTangent"], key["arriveTangentWeight"], key["leaveTangent"],
                       key["leaveTangentWeight"])


def read_keys(ue5, keys):
    """uasset_reader로 TArray<FRichCurveKey> 값 byte를 읽는다(ue5 < COMPLETE_TYPE_NAME이면 inner 태그가 붙는다)."""
    names = ["None", "Keys", "StructProperty", "RichCurveKey"]
    body = b"".join(key_bytes(key) for key in keys)
    data = struct.pack("<i", len(keys))
    if ue5 < UE5_COMPLETE_TAGS:
        # LoadPropertyTagNoFullType: Name·Type·Size·ArrayIndex·StructName·StructGuid·HasPropertyGuid.
        data += (fname_bytes(names, "Keys") + fname_bytes(names, "StructProperty") + struct.pack("<ii", len(body), 0)
                 + fname_bytes(names, "RichCurveKey") + bytes(16) + b"\0")
        type_name = ("ArrayProperty", [("StructProperty", [])])
    else:
        type_name = ("ArrayProperty", [("StructProperty", [("RichCurveKey", [])])])
    data += body
    package = object.__new__(uasset_reader.Package)
    package.data, package.names, package.ue5, package.text_dev_notes, package.soft_path_count = data, names, ue5, False, 0
    reader = uasset_reader.Reader(data, names, 0, len(data))
    value = package.read_value(reader, type_name, len(data), False)
    return value, reader.pos == len(data)


def test_rich_curve_key_read():
    # FRichCurveKey::Serialize(RichCurve.cpp 163–183)는 태그 없는 27 byte다. 옛 판 배열은 inner struct 태그가 앞에 온다.
    keys = [rich_key(0.0, 0.451019, RCIM_CUBIC, RCTM_USER, RCTWM_BOTH, (0.5, 0.25, -0.5, 0.125)),
            rich_key(1.0, -2.0)]
    expected = [{name: struct.unpack("<f", struct.pack("<f", value))[0] if isinstance(value, float) else value
                 for name, value in key.items()} for key in keys]
    return (len(key_bytes(keys[0])) == 27 and read_keys(UE5_COMPLETE_TAGS, keys) == (expected, True)
            and read_keys(UE5_LEGACY_TAGS, keys) == (expected, True) and read_keys(UE5_LEGACY_TAGS, []) == ([], True))


def test_curve_omitted_defaults():
    # 태그가 모두 생략된 DI는 UE 기본값이다(CurveBase.cpp·Curve.cpp 생성자, FRealCurve — 09.11.9 표 행마다).
    document, warnings, luts = curve_graph({})
    entry = document["version"]["portDefaults"]
    float_lut = [luts[0]["lut"][field] for field in ("LUTMinTime", "LUTMaxTime", "LUTInvTimeRange",
                                                      "LUTNumSamplesMinusOne")]
    return (entry == [{"node": node_id(INPUT), "class": "CurvePort", "properties": {
        "useLut": True, "optimizeLut": True, "overrideOptimizeThreshold": False,
        "optimizeThreshold": struct.unpack("<f", struct.pack("<f", 0.01))[0], "exposeCurve": False,
        "exposedName": "Float Curve",
        "curve": {"keys": [], "defaultValue": None, "preExtrapolation": "Constant", "postExtrapolation": "Constant"}}}]
        and not warnings and luts[0]["lut"]["values"] == [0]
        and float_lut == [0, 0x3F800000, 0x3F800000, 0]
        and find(document, INPUT)["properties"]["value"]["type"] == "CurvePort")


def test_curve_written_fields():
    # 적힌 칸은 그 값이다(기본값과 같은 칸도 낸다). 저장 LUT 칸은 float bit다.
    props = {"Curve": rich_curve([rich_key(0.25, 1.0, RCIM_CUBIC, RCTM_USER, tangents=(0.0, 0.0, -1.25, 0.0))],
                                 DefaultValue=2.5, PreInfinityExtrap="RCCE_Linear",
                                 PostInfinityExtrap="ERichCurveExtrapolation::RCCE_Oscillate"),
             "bUseLUT": False, "bOptimizeLUT": False, "bOverrideOptimizeThreshold": True, "OptimizeThreshold": 0.5,
             "bExposeCurve": True, "ExposedName": "Lathe", "ShaderLUT": [1.0, 0.5], "LUTMinTime": 0.25,
             "LUTInvTimeRange": 2.0, "LUTNumSamplesMinusOne": 1.0, "MergeId": "0" * 32, "ExposedTexture": {"ref": ""}}
    document, _, luts = curve_graph(props)
    properties = document["version"]["portDefaults"][0]["properties"]
    return (properties == {
        "useLut": False, "optimizeLut": False, "overrideOptimizeThreshold": True, "optimizeThreshold": 0.5,
        "exposeCurve": True, "exposedName": "Lathe",
        "curve": {"keys": [rocks_key(0.25, 1.0, "Cubic", "User", tangents=(0.0, 0.0, -1.25, 0.0))],
                  "defaultValue": 2.5, "preExtrapolation": "Linear", "postExtrapolation": "Oscillate"}}
        and luts == [{"script": PATH, "node": node_id(INPUT), "input": "Curve", "class": "CurvePort", "lut": {
            "values": [0x3F800000, 0x3F000000], "LUTMinTime": 0x3E800000, "LUTMaxTime": 0x3F800000,
            "LUTInvTimeRange": 0x40000000, "LUTNumSamplesMinusOne": 0x3F800000}}])


def test_curve_value_rules():
    # MAX_flt 기본값은 기본값 없음, RCCE_None은 Cycle, SmartAuto는 User + 경고, 숨은 None 방식·NaN은 ConvertError.
    document, warnings, _ = curve_graph({"Curve": rich_curve(
        [rich_key(0.0, 1.0, RCIM_CUBIC, RCTM_SMART_AUTO, tangents=(0.5, 0.0, 0.5, 0.0))], DefaultValue=UE_MAX_FLT,
        PreInfinityExtrap="RCCE_None", PostInfinityExtrap="RCCE_None")})
    curve = document["version"]["portDefaults"][0]["properties"]["curve"]
    return (curve == {"keys": [rocks_key(0.0, 1.0, "Cubic", "User", tangents=(0.5, 0.0, 0.5, 0.0))],
                      "defaultValue": None, "preExtrapolation": "Cycle", "postExtrapolation": "Cycle"}
            and len(warnings) == 1 and "SmartAuto" in warnings[0]
            and curve_fails({"Curve": rich_curve([rich_key(0.0, 1.0, RCIM_NONE)])}, "interp mode 3")
            and curve_fails({"Curve": rich_curve([rich_key(0.0, 1.0, tangent=RCTM_NONE)])}, "tangent mode 3")
            and curve_fails({"Curve": rich_curve([rich_key(0.0, float("nan"))])}, "NaN")
            and curve_fails({"Curve": rich_curve(PreInfinityExtrap="RCCE_Bogus")}, "RCCE_Bogus")
            and curve_fails({"Curve": rich_curve(Bogus=1)}, "unknown RichCurve fields")
            and curve_fails({"Bogus": 1}, "unknown NiagaraDataInterfaceCurve fields")
            and curve_graph({"Curve": rich_curve([rich_key(float("inf"), 1.0)])})[0]["version"]["portDefaults"][0]
            ["properties"]["curve"]["keys"][0]["time"] == "inf")


def test_curve_class_mapping():
    # 커브 DI 다섯 class → 포트, 성분 칸 이름, class별 ExposedName 기본값. 대응 없는 DI 타입은 dataPort다.
    if list(curve_graph({})[0]["version"]["portDefaults"][0]["properties"]) != [*CURVE_COMMON_FIELDS, "curve"]:
        return False
    cases = [("NiagaraDataInterfaceVector2DCurve", "Vector2CurvePort", ["xCurve", "yCurve"], "Vector2 Curve"),
             ("NiagaraDataInterfaceVectorCurve", "VectorCurvePort", ["xCurve", "yCurve", "zCurve"], "Vector3 Curve"),
             ("NiagaraDataInterfaceVector4Curve", "Vector4CurvePort", ["xCurve", "yCurve", "zCurve", "wCurve"],
              "Vector4 Curve"),
             ("NiagaraDataInterfaceColorCurve", "ColorCurvePort", ["redCurve", "greenCurve", "blueCurve", "alphaCurve"],
              "Color Curve")]
    for cls, port, fields, exposed in cases:
        document, _, luts = curve_graph({}, cls, "/Script/Niagara." + cls)
        entry = document["version"]["portDefaults"][0]
        if (entry["class"] != port or entry["properties"]["exposedName"] != exposed
                or list(entry["properties"])[len(CURVE_COMMON_FIELDS):] != fields
                or find(document, INPUT)["properties"]["value"]["type"] != port
                or luts[0]["lut"]["values"] != [0] * len(fields)):
            return False
    unmapped = run([curve_input(INPUT, None, UNMAPPED_DI)])
    return (find(unmapped, INPUT)["properties"]["value"]["type"] == "dataPort" and "portDefaults" not in unmapped["version"]
            and curve_fails({}, "does not match the input type", "NiagaraDataInterfaceVector2DCurve", CURVE_DI))


def test_blocked_ports():
    # 막힌 포트 테이블(9.23.5 PU8h3, PUD112): 등급은 B·C·later뿐이고 대응 테이블과 겹치지 않으며, 등급 A DI는 모두
    # 대응이 있다. B·C의 계획 포트 이름은 9.4절 테이블에 한 줄 있고 등급이 같다. 테이블에 없는 DI 타입은 ConvertError다.
    mapped = set(ue2plume.CURVE_PORTS) | set(ue2plume.DATA_PORTS)
    blocked = ue2plume.BLOCKED_PORTS
    doc = (HERE.parents[1] / "Docs/Design/Plume/09-DataPorts.ko.md").read_text(encoding="utf-8")
    if any(tier not in ue2plume.BLOCKED_PORT_TIERS for _, tier in blocked.values()) or set(blocked) & mapped:
        return False
    if any(cls not in mapped for cls in TIER_A_DATA_INTERFACES):
        return False
    # B·C 줄은 9.4절 테이블에서 그 포트 이름이 있는 줄의 등급 칸(넷째 칸 — "B(PU9)"처럼 단계가 붙을 수 있다)과 같다.
    rows = [[cell.strip() for cell in line.split("|")[1:-1]] for line in doc.splitlines() if line.startswith("| `")]
    for port, tier in blocked.values():
        if tier == "later":
            continue
        tiers = [row[3] for row in rows if len(row) == 5 and f"`{port}`" in row[0]]
        if len(tiers) != 1 or tiers[0].split("(")[0] != tier:
            return False
    if len({port for port, _ in blocked.values()}) != len(blocked):
        return False
    try:
        run([curve_input(INPUT, None, UNKNOWN_DI)])
        return False
    except ConvertError as error:
        if "no BLOCKED_PORTS row" not in str(error):
            return False
    return find(run([curve_input(INPUT, None, UNMAPPED_DI)]), INPUT)["properties"]["value"]["type"] == "dataPort"


def test_curve_port_call_types():
    # 포트 함수 호출의 portType과 DI 핀 타입은 포트 class다(대응 없는 DI는 dataPort — 컴파일이 UnsupportedFeature).
    def call(ref):
        return node("NiagaraNodeFunctionCall", "Call", [pin("Curve", "in", ref, links=[f"{INPUT}.Curve"]),
                                                       pin("X", "in", FLOAT, default="0.0"),
                                                       pin("Value", "out", FLOAT)],
                    {"Signature": {"Name": "SampleCurve"}, "FunctionScript": {}, "FunctionDisplayName": "Call"})
    document = run([curve_input(INPUT, "Di", CURVE_DI), call(CURVE_DI)], [curve_di(INPUT, "Di", {})])
    blocked = run([curve_input(INPUT, None, UNMAPPED_DI), call(UNMAPPED_DI)])
    value = find(document, "Call")["properties"]["value"]
    # 데이터만 쓰는 포트(09.12.6 PU8f1)도 portType·DI 핀 타입이 포트 class다.
    data_ports = []
    for cls, ref, port in (("NiagaraDataInterfaceCurlNoise", CURL_NOISE_DI, "CurlNoisePort"),
                           ("NiagaraDataInterfaceEmitterProperties", EMITTER_PROPERTIES_DI, "EmitterPropertiesPort")):
        data = run([curve_input(INPUT, "Di", ref), call(ref)], [curve_di(INPUT, "Di", {}, cls)])
        data_value = find(data, "Call")["properties"]["value"]
        data_ports.append(data_value["portType"] == port and data_value["inputs"][0]["type"] == port)
    return (value["portType"] == "CurvePort" and value["inputs"][0]["type"] == "CurvePort"
            and find(blocked, "Call")["properties"]["value"]["portType"] == "dataPort" and all(data_ports))


def test_curve_same_name_inputs():
    # 같은 이름 Input 노드마다 원소를 낸다. DI 칸이 다르면 ConvertError다(UE 노출 입력은 하나).
    def graph(second_value):
        first, second = curve_input(INPUT, "Di"), curve_input("NiagaraNodeInput_1", "Di")
        extra = [curve_di(INPUT, "Di", {"Curve": rich_curve([rich_key(0.0, 1.0)])}),
                 curve_di("NiagaraNodeInput_1", "Di", {"Curve": rich_curve([rich_key(0.0, second_value)])})]
        return run([first, second], extra)
    try:
        graph(2.0)
        differ = False
    except ConvertError as error:
        differ = "different data interface default" in str(error)
    same = graph(1.0)["version"]["portDefaults"]
    return differ and [item["node"] for item in same] == [node_id(INPUT), node_id("NiagaraNodeInput_1")]


def test_curve_rejected_subobjects():
    # CurveAsset이 있거나, 대응 없는 DI 하위 객체이거나, DI 하위 객체 없는 커브 Input이면 ConvertError다.
    unmapped = curve_input(INPUT, "Di", UNMAPPED_DI)
    return (curve_fails({"CurveAsset": {"ref": "/Game/Curves.Lathe"}}, "CurveAsset is set")
            and curve_graph({"CurveAsset": {"ref": ""}})[0]["version"]["portDefaults"][0]["class"] == "CurvePort"
            and raises([unmapped], "no port rule", [curve_di(INPUT, "Di", {}, UNMAPPED_DI_CLASS)])
            and raises([curve_input(INPUT, None)], "has no data interface object")
            and raises([curve_input(INPUT, "Missing")], "is not an export"))


def test_ue_luts_header():
    # --ue-luts 헤더: 원소마다 스크립트·노드·Input·class·칸 넷·값(float bit hex), 값 배열은 원소 번호 이름.
    record = {"script": "Modules/A", "node": node_id(INPUT), "input": "Curve", "class": "CurvePort",
              "lut": {"values": [0x3F800000, 0], "LUTMinTime": 0, "LUTMaxTime": 0x3F800000,
                      "LUTInvTimeRange": 0x3F800000, "LUTNumSamplesMinusOne": 0x3F800000}}
    text = generate_library.ue_luts_header([record])
    return ("inline constexpr uint32 CurveUeLut0Values[] = {\n    0x3F800000, 0x00000000,\n};" in text
            and f'.node = "{node_id(INPUT)}",' in text and '.portClass = "CurvePort",' in text
            and ".samplesMinusOne = 0x3F800000," in text and ".valueCount = 2," in text
            and text.startswith("// Generated by") and text.endswith("} // namespace rocks::plume_cook_test\n"))


def test_ue_luts_full_list():
    # 경로 인자를 줘도 --ue-luts는 SCRIPTS 전체에서 만든다(convert_script를 SCRIPTS마다 부른다 — 패키지 없이 확인).
    seen = []
    original, original_ids = generate_library.convert_script, generate_library.load_ids
    generate_library.convert_script = lambda content, script, ids, ue_luts=None, warnings=None, notices=None: (
        seen.append((script["path"], ue_luts is not None)) or ("", 0, 0))
    generate_library.load_ids = lambda: {script["path"]: (ZERO_GUID, ZERO_GUID) for script in generate_library.SCRIPTS}
    first = generate_library.SCRIPTS[0]["path"]
    with tempfile.TemporaryDirectory() as folder:
        header = Path(folder) / "Luts.h"
        argv, sys.argv = sys.argv, ["generate_library.py", folder, "--dry", "--ue-luts", str(header), first]
        environment = dict(generate_library.os.environ)
        generate_library.os.environ["ROCKS_CLANG_FORMAT"] = sys.executable
        original_run = generate_library.subprocess.run
        generate_library.subprocess.run = lambda *args, **kwargs: None
        try:
            generate_library.main()
        finally:
            sys.argv = argv
            generate_library.convert_script, generate_library.load_ids = original, original_ids
            generate_library.subprocess.run = original_run
            generate_library.os.environ.clear()
            generate_library.os.environ.update(environment)
        written = header.read_text(encoding="utf-8")
    full = [(script["path"], True) for script in generate_library.SCRIPTS]
    return seen == [(first, False)] + full and written.startswith("// Generated by")


def test_data_port_mapping():
    # 데이터만 쓰는 DI 둘(09.12.6 PU8f1): 생략된 태그는 UE 기본값, 칸·enum 글 대응, 모르는 칸·값은 ConvertError.
    # 저장 LUT 기록은 커브 DI만 낸다.
    def entry(props, cls, ref):
        document, _, luts = curve_graph(props, cls, ref)
        if luts or find(document, INPUT)["properties"]["value"]["type"] != document["version"]["portDefaults"][0]["class"]:
            return None
        return document["version"]["portDefaults"][0]

    def curl(props):
        return entry(props, "NiagaraDataInterfaceCurlNoise", CURL_NOISE_DI)

    def emitter(binding):
        props = {} if binding is None else {"EmitterBinding": {"_struct": EMITTER_BINDING, **binding}}
        return entry(props, "NiagaraDataInterfaceEmitterProperties", EMITTER_PROPERTIES_DI)

    def fails(props, text, cls, ref):
        return curve_fails(props, text, cls, ref)

    self_mode = "ENiagaraDataInterfaceEmitterBindingMode::Self"
    checks = [
        curl({}) == {"class": "CurlNoisePort", "node": curl({})["node"], "properties": {"seed": 0}},
        curl({"Seed": UINT32_MAX})["properties"] == {"seed": UINT32_MAX},
        emitter(None)["class"] == "EmitterPropertiesPort",
        emitter(None)["properties"] == {"emitterBinding": {"mode": "Other", "emitterName": ""}},
        emitter({"BindingMode": self_mode, "EmitterName": "Sparks"})["properties"]
        == {"emitterBinding": {"mode": "Self", "emitterName": "Sparks"}},
        emitter({"EmitterName": "None"})["properties"]["emitterBinding"]["emitterName"] == "",
        fails({"Seed": -1}, "is not a uint32", "NiagaraDataInterfaceCurlNoise", CURL_NOISE_DI),
        fails({"Seed": UINT32_MAX + 1}, "is not a uint32", "NiagaraDataInterfaceCurlNoise", CURL_NOISE_DI),
        fails({"Seed": 1, "Extra": 2}, "unknown NiagaraDataInterfaceCurlNoise fields", "NiagaraDataInterfaceCurlNoise",
              CURL_NOISE_DI),
        fails({"Other": 1}, "unknown NiagaraDataInterfaceEmitterProperties fields",
              "NiagaraDataInterfaceEmitterProperties", EMITTER_PROPERTIES_DI),
        fails({"EmitterBinding": {"_struct": EMITTER_BINDING, "BindingMode": "Bogus"}}, "has no Rocks value",
              "NiagaraDataInterfaceEmitterProperties", EMITTER_PROPERTIES_DI),
        fails({"EmitterBinding": {"_struct": EMITTER_BINDING, "Extra": 1}}, "EmitterBinding: unknown fields",
              "NiagaraDataInterfaceEmitterProperties", EMITTER_PROPERTIES_DI),
        fails({"EmitterBinding": {"_struct": "Other"}}, "not a NiagaraDataInterfaceEmitterBinding",
              "NiagaraDataInterfaceEmitterProperties", EMITTER_PROPERTIES_DI),
        # DI class와 Input 타입이 다르면 ConvertError다(커브 규칙과 같다).
        fails({}, "does not match the input type", "NiagaraDataInterfaceCurlNoise", EMITTER_PROPERTIES_DI),
    ]
    blocked = raises([curve_input(INPUT, None, CURL_NOISE_DI)], "has no data interface object")
    return all(checks) and blocked


def test_renderer_info_port_mapping():
    # 렌더러 정보 DI 둘(09.14.11 PU8f3): 칸이 없거나 None이거나 빈 참조면 빈 참조(속성 없음), 객체 경로는 PU20 몫이라
    # ConvertError(PUD303), 참조가 아닌 값·모르는 칸도 ConvertError다.
    def entry(props, cls, ref):
        document, _, luts = curve_graph(props, cls, ref)
        if luts:
            return None
        return document["version"]["portDefaults"][0]

    def fails(props, text, cls, ref):
        return curve_fails(props, text, cls, ref)

    sprite = (SPRITE_RENDERER_INFO, SPRITE_RENDERER_INFO_DI)
    mesh = (MESH_RENDERER_INFO, MESH_RENDERER_INFO_DI)
    checks = [
        entry({}, *sprite)["class"] == "SpriteRendererInfoPort",
        entry({}, *sprite)["properties"] == {},
        entry({"SpriteRenderer": None}, *sprite)["properties"] == {},
        entry({"SpriteRenderer": {"ref": ""}}, *sprite)["properties"] == {},
        entry({}, *mesh)["class"] == "MeshRendererInfoPort",
        entry({"MeshRenderer": {"ref": ""}}, *mesh)["properties"] == {},
        fails({"SpriteRenderer": {"ref": RENDERER_PATH}}, "cannot be carried", *sprite),
        fails({"MeshRenderer": {"ref": RENDERER_PATH}}, "cannot be carried", *mesh),
        fails({"SpriteRenderer": "Renderer"}, "not an object reference", *sprite),
        fails({"MeshRenderer": {"ref": "", "extra": 1}}, "not an object reference", *mesh),
        # 다른 DI의 칸 이름은 모르는 칸이다.
        fails({"MeshRenderer": None}, f"unknown {SPRITE_RENDERER_INFO} fields", *sprite),
        fails({"SpriteRenderer": None}, f"unknown {MESH_RENDERER_INFO} fields", *mesh),
        fails({}, "does not match the input type", SPRITE_RENDERER_INFO, MESH_RENDERER_INFO_DI),
    ]
    return all(checks)


EXPORT_DI_CLASS = "NiagaraDataInterfaceExport"
EXPORT_DI = f"/Script/Niagara.{EXPORT_DI_CLASS}"
UOBJECT_CLASS = "/Script/CoreUObject.Object"


def export_binding(name, ref=UOBJECT_CLASS):
    parameter = {"_struct": "NiagaraVariableBase", "Name": name}
    if ref is not None:
        parameter["type"] = {"ClassStructOrEnum": {"ref": ref}}
    return {"_struct": "NiagaraUserParameterBinding", "Parameter": parameter}


def test_export_port_mapping():
    # Export DI(09.15.10 PU8f4): 생략 태그는 UE 기본값(빈 binding, FixedSize, 64, 1.0), binding 타입 칸이 없으면
    # UObject, GPU 칸은 값 그대로 옮긴다. UObject가 아닌 타입·모르는 enum·음수·NaN·모르는 칸은 ConvertError다.
    def entry(props):
        document, _, luts = curve_graph(props, EXPORT_DI_CLASS, EXPORT_DI)
        if luts:
            return None
        return document["version"]["portDefaults"][0]

    def fails(props, text):
        return curve_fails(props, text, EXPORT_DI_CLASS, EXPORT_DI)

    defaults = {"callbackHandlerParameter": {"name": ""}, "gpuAllocationMode": "FixedSize",
                "gpuAllocationFixedSize": 64, "gpuAllocationPerParticleSize": 1.0}
    written = {"CallbackHandlerParameter": export_binding("User.Handler"),
               "GPUAllocationMode": "ENDIExport_GPUAllocationMode::PerParticle", "GPUAllocationFixedSize": 12,
               "GPUAllocationPerParticleSize": 2.5}
    checks = [
        entry({})["class"] == "ExportPort",
        entry({})["properties"] == defaults,
        entry(written)["properties"] == {"callbackHandlerParameter": {"name": "User.Handler"},
                                         "gpuAllocationMode": "PerParticle", "gpuAllocationFixedSize": 12,
                                         "gpuAllocationPerParticleSize": 2.5},
        # 타입 칸이 없으면 UObject(UE 생성자), None 이름은 빈 binding이다.
        entry({"CallbackHandlerParameter": export_binding("User.Handler", None)})["properties"]
        ["callbackHandlerParameter"] == {"name": "User.Handler"},
        entry({"CallbackHandlerParameter": export_binding("None")})["properties"]["callbackHandlerParameter"]
        == {"name": ""},
        # 0 크기·음수 고정 크기는 UE 범위 안이다(PerParticle은 ClampMin 0, FixedSize는 범위 없음).
        entry({"GPUAllocationPerParticleSize": 0.0})["properties"]["gpuAllocationPerParticleSize"] == 0.0,
        entry({"GPUAllocationFixedSize": -1})["properties"]["gpuAllocationFixedSize"] == -1,
        fails({"CallbackHandlerParameter": export_binding("User.Handler", "/Script/Engine.StaticMesh")},
              "is not UObject"),
        # 타입 칸의 ClassStructOrEnum이 dict가 아니면(손상된 원본) AttributeError가 아니라 ConvertError다.
        fails({"CallbackHandlerParameter": {"_struct": "NiagaraUserParameterBinding", "Parameter": {
            "name": "User.Handler", "type": {"ClassStructOrEnum": "Object"}}}}, "is not UObject"),
        fails({"CallbackHandlerParameter": {"_struct": "NiagaraVariable"}}, "not a NiagaraUserParameterBinding"),
        fails({"CallbackHandlerParameter": {"_struct": "NiagaraUserParameterBinding", "Extra": 1}},
              "not a NiagaraUserParameterBinding"),
        fails({"CallbackHandlerParameter": {"_struct": "NiagaraUserParameterBinding", "Parameter": {"Bogus": 1}}},
              "not a parameter variable"),
        fails({"GPUAllocationMode": "ENDIExport_GPUAllocationMode::Bogus"}, "has no Rocks value"),
        fails({"GPUAllocationPerParticleSize": -1.0}, "is not a finite size"),
        fails({"GPUAllocationPerParticleSize": float("nan")}, "is not a finite size"),
        fails({"GPUAllocationPerParticleSize": float("inf")}, "is not a finite size"),
        fails({"GPUAllocationFixedSize": 1 << 31}, "GPUAllocationFixedSize"),
        fails({"Bogus": 1}, "unknown NiagaraDataInterfaceExport fields"),
    ]
    return all(checks)


def test_renderer_info_enums():
    # 렌더러 정보 출력 enum 셋(09.14.2 PU8f3): UE 타입 → Plume 엔진 enum, UE C++ 항목 차례가 Rocks 엔진 enum
    # 테이블의 값과 이름 그대로 맞는다.
    rocks = load_rocks_enums(ENGINE)
    pairs = [("ENiagaraRendererSourceDataMode", "PlumeRendererSourceMode"),
             ("ENiagaraSpriteAlignment", "PlumeSpriteAlignment"),
             ("ENiagaraSpriteFacingMode", "PlumeSpriteFacing")]
    enums = Enums(None, ENGINE)
    checks = []
    for ue, plume in pairs:
        checks.append(ue2plume.rocks_type(f"/Script/Niagara.{ue}") == plume)
        names = ue2plume.NATIVE_ENUMS[ue]
        checks.append(rocks[plume] == dict(enumerate(names)))
        checks.extend(enums.value(f"/Script/Niagara.{ue}", name) == index for index, name in enumerate(names))
    # 단언 수: enum마다 타입 대응·테이블 대조 둘과 항목마다 값 하나(항목 2·4·6).
    per_enum = 2
    item_counts = [2, 4, 6]
    return all(checks) and len(checks) == per_enum * len(pairs) + sum(item_counts)


def array_di(cls):
    return f"/Script/Niagara.{cls}"


def test_array_port_mapping():
    # 배열 DI 열둘(09.13.8 PU8f2): 생략 태그는 UE 기본값(MaxElements 0, SyncCpuToGpu, 빈 배열), 값 칸은 values,
    # Internal* 칸은 읽지 않는다. 원소 꼴마다 대응, 범위 밖·NaN·모르는 칸은 ConvertError다.
    def entry(cls, props):
        document, _, luts = curve_graph(props, cls, array_di(cls))
        if luts:
            return None
        return document["version"]["portDefaults"][0]

    def values(cls, field, items):
        return entry(cls, {field: items})["properties"]["values"]

    def fails(cls, props, text):
        return curve_fails(props, text, cls, array_di(cls))

    f32 = lambda value: struct.unpack("<f", struct.pack("<f", value))[0]
    classes = all(entry(cls, {})["class"] == port and entry(cls, {})["properties"]
                  == {"maxElements": 0, "gpuSyncMode": "SyncCpuToGpu", "values": []}
                  for cls, (port, _, _) in ue2plume.ARRAY_PORTS.items())
    matrix = [float(index) + 0.1 for index in range(16)]
    checks = [
        classes and len(ue2plume.ARRAY_PORTS) == 12,
        entry("NiagaraDataInterfaceArrayFloat", {"MaxElements": 8, "GpuSyncMode": "ENiagaraGpuSyncMode::SyncBoth",
                                                 "InternalFloatData": [1.0]})["properties"]
        == {"maxElements": 8, "gpuSyncMode": "SyncBoth", "values": []},
        values("NiagaraDataInterfaceArrayFloat", "FloatData", [0.1, float("inf")]) == [f32(0.1), "inf"],
        values("NiagaraDataInterfaceArrayFloat2", "FloatData", [[1.0, 2.0]]) == [{"x": 1.0, "y": 2.0}],
        values("NiagaraDataInterfaceArrayFloat3", "FloatData", [[1.0, 2.0, 3.0]]) == [{"x": 1.0, "y": 2.0, "z": 3.0}],
        values("NiagaraDataInterfaceArrayPosition", "PositionData", [{"_struct": "NiagaraPosition", "X": 1.0, "Z": 3.0}])
        == [{"x": 1.0, "y": 0.0, "z": 3.0}],
        values("NiagaraDataInterfaceArrayFloat4", "FloatData", [[1.0, 2.0, 3.0, 4.0]])
        == [{"x": 1.0, "y": 2.0, "z": 3.0, "w": 4.0}],
        values("NiagaraDataInterfaceArrayColor", "ColorData", [[0.5, 0.25, 1.0, 1.0]])
        == [{"r": 0.5, "g": 0.25, "b": 1.0, "a": 1.0}],
        values("NiagaraDataInterfaceArrayQuat", "QuatData", [[0.0, 0.0, 0.0, 1.0]])
        == [{"x": 0.0, "y": 0.0, "z": 0.0, "w": 1.0}],
        values("NiagaraDataInterfaceArrayMatrix", "MatrixData", [matrix]) == [{"m": [f32(value) for value in matrix]}],
        values("NiagaraDataInterfaceArrayInt32", "IntData", [-(1 << 31), (1 << 31) - 1]) == [-(1 << 31), (1 << 31) - 1],
        values("NiagaraDataInterfaceArrayUInt8", "IntData", [0, 255]) == [0, 255],
        values("NiagaraDataInterfaceArrayBool", "BoolData", [True, False]) == [True, False],
        values("NiagaraDataInterfaceArrayNiagaraID", "IntData", [{"_struct": "NiagaraID", "Index": 3, "AcquireTag": 9},
                                                                 {"_struct": "NiagaraID"}])
        == [{"index": 3, "acquireTag": 9}, {"index": -1, "acquireTag": -1}],
        fails("NiagaraDataInterfaceArrayFloat", {"MaxElements": -1}, "is negative"),
        fails("NiagaraDataInterfaceArrayFloat", {"GpuSyncMode": "ENiagaraGpuSyncMode::Bogus"}, "has no Rocks value"),
        fails("NiagaraDataInterfaceArrayFloat", {"PositionData": []}, "unknown NiagaraDataInterfaceArrayFloat fields"),
        fails("NiagaraDataInterfaceArrayFloat", {"FloatData": [float("nan")]}, "NaN cannot be carried"),
        fails("NiagaraDataInterfaceArrayFloat3", {"FloatData": [[1.0, 2.0]]}, "not a 3 component vec3"),
        fails("NiagaraDataInterfaceArrayPosition", {"PositionData": [[1.0, 2.0, 3.0]]}, "not a NiagaraPosition"),
        fails("NiagaraDataInterfaceArrayPosition", {"PositionData": [{"_struct": "NiagaraPosition", "W": 1.0}]},
              "unknown NiagaraPosition fields"),
        fails("NiagaraDataInterfaceArrayMatrix", {"MatrixData": [[1.0] * 15]}, "not a 16 value matrix"),
        fails("NiagaraDataInterfaceArrayInt32", {"IntData": [1 << 31]}, "is not an int32"),
        fails("NiagaraDataInterfaceArrayUInt8", {"IntData": [256]}, "is not a uint8"),
        fails("NiagaraDataInterfaceArrayUInt8", {"IntData": [-1]}, "is not a uint8"),
        fails("NiagaraDataInterfaceArrayBool", {"BoolData": [1]}, "is not a bool"),
        fails("NiagaraDataInterfaceArrayNiagaraID", {"IntData": [{"_struct": "NiagaraID", "Extra": 1}]},
              "unknown NiagaraID fields"),
        fails("NiagaraDataInterfaceArrayNiagaraID", {"IntData": [[1, 2]]}, "not a NiagaraID"),
    ]
    return all(checks)


def test_matrix_native_read():
    # TMatrix<double>::Serialize(Core/Public/Math/Matrix.h)는 double 16개를 M[0][0]부터 행 우선 차례로 쓴다.
    data = struct.pack("<16d", *[float(index) for index in range(16)])
    reader = uasset_reader.Reader(data, ["None"], 0, len(data))
    return uasset_reader.NATIVE_STRUCTS["Matrix"](reader) == [float(index) for index in range(16)] \
        and reader.pos == len(data)


def test_port_call_function_version():
    # 포트 함수 호출 노드에 UE Signature.FunctionVersion을 쓴다(0은 쓰지 않는다 — PUD294).
    ref = array_di("NiagaraDataInterfaceArrayFloat")

    def call(signature):
        return node("NiagaraNodeFunctionCall", "Call", [pin("Array", "in", ref, links=[f"{INPUT}.Array"]),
                                                       pin("Num", "out", INT)],
                    {"Signature": signature, "FunctionScript": {}, "FunctionDisplayName": "Call"})

    def value(signature):
        document = run([curve_input(INPUT, "Di", ref, "Array"), call(signature)],
                       [curve_di(INPUT, "Di", {}, "NiagaraDataInterfaceArrayFloat")])
        return find(document, "Call")["properties"]["value"]

    old = value({"Name": "GetNum"})
    new = value({"Name": "Length", "FunctionVersion": 1})
    bad = raises([curve_input(INPUT, "Di", ref, "Array"), call({"Name": "Length", "FunctionVersion": -1})],
                 "is not a uint32", [curve_di(INPUT, "Di", {}, "NiagaraDataInterfaceArrayFloat")])
    return ("functionVersion" not in old and old["function"] == "GetNum" and old["portType"] == "FloatArrayPort"
            and new["functionVersion"] == 1 and new["function"] == "Length" and bad)


def test_particle_read_port_mapping():
    # ParticleRead DI(09.16.9 PU8f5): EmitterBinding은 다른 결합 DI와 같고, 옛 칸 EmitterName(FString)이 비지 않으면
    # UE PostLoad처럼 Other 결합으로 이긴다. 빈 옛 칸은 결합을 그대로 둔다. 모르는 칸·글 아닌 옛 칸은 ConvertError다.
    cls = "NiagaraDataInterfaceParticleRead"
    ref = array_di(cls)
    self_mode = "ENiagaraDataInterfaceEmitterBindingMode::Self"

    def read(props):
        document, _, luts = curve_graph(props, cls, ref)
        entry = document["version"]["portDefaults"][0]
        return None if luts or entry["class"] != "ParticleReadPort" else entry["properties"]

    def binding(fields):
        return {"EmitterBinding": {"_struct": EMITTER_BINDING, **fields}}

    checks = [
        read({}) == {"emitterBinding": {"mode": "Other", "emitterName": ""}},
        read(binding({"BindingMode": self_mode}))["emitterBinding"] == {"mode": "Self", "emitterName": ""},
        read(binding({"EmitterName": "Sparks"}))["emitterBinding"] == {"mode": "Other", "emitterName": "Sparks"},
        # 옛 칸이 Self 결합도 이긴다(UE PostLoad — 옛 칸을 Other 결합 이름으로 옮긴다).
        read({**binding({"BindingMode": self_mode}), "EmitterName": "Legacy"})["emitterBinding"]
        == {"mode": "Other", "emitterName": "Legacy"},
        read({"EmitterName": "Legacy"})["emitterBinding"] == {"mode": "Other", "emitterName": "Legacy"},
        read({**binding({"BindingMode": self_mode}), "EmitterName": ""})["emitterBinding"]
        == {"mode": "Self", "emitterName": ""},
        curve_fails({"EmitterName": 3}, "EmitterName: 3 is not a string", cls, ref),
        curve_fails({"Other": 1}, "unknown NiagaraDataInterfaceParticleRead fields", cls, ref),
        curve_fails(binding({"BindingMode": "Bogus"}), "has no Rocks value", cls, ref),
        curve_fails({}, "does not match the input type", cls, EMITTER_PROPERTIES_DI),
    ]
    return all(checks)


def test_camera_port_mapping():
    # Camera DI(09.18.9 PU8g1): 칸 둘을 옮기고 생략된 태그는 UE 기본값(0, 참)이다. 음수 번호도 그대로 옮긴다(실행이
    # 범위 밖으로 다룬다). int32 아닌 번호·bool 아닌 이번 프레임 칸·모르는 칸은 ConvertError다.
    cls = "NiagaraDataInterfaceCamera"
    ref = array_di(cls)
    second_player = 1
    negative_player = -1

    def read(props):
        document, _, luts = curve_graph(props, cls, ref)
        entry = document["version"]["portDefaults"][0]
        return None if luts or entry["class"] != "CameraPort" else entry["properties"]

    checks = [
        read({}) == {"playerControllerIndex": 0, "requireCurrentFrameData": True},
        read({"PlayerControllerIndex": second_player, "bRequireCurrentFrameData": False})
        == {"playerControllerIndex": second_player, "requireCurrentFrameData": False},
        read({"PlayerControllerIndex": negative_player})["playerControllerIndex"] == negative_player,
        curve_fails({"PlayerControllerIndex": True}, "is not an int32", cls, ref),
        curve_fails({"PlayerControllerIndex": 1 << 31}, "is not an int32", cls, ref),
        curve_fails({"bRequireCurrentFrameData": 1}, "is not a bool", cls, ref),
        curve_fails({"Other": 1}, "unknown NiagaraDataInterfaceCamera fields", cls, ref),
    ]
    return all(checks)


def test_split_screen_enum():
    # GetSplitscreenInfo 출력 enum(09.18.9 PU8g1): UE ESplitScreenType → PlumeSplitScreenType, UE 항목 차례(개수
    # 마커 SplitTypeCount 뺌)가 EnginePlume enum 테이블의 값과 맞고 이름은 밑줄만 다르다.
    rocks = load_rocks_enums(ENGINE)["PlumeSplitScreenType"]
    names = ue2plume.NATIVE_ENUMS["ESplitScreenType"]
    enums = Enums(None, ENGINE)
    ref = "/Script/Engine.ESplitScreenType"
    entry_count = 11
    checks = [ue2plume.rocks_type(ref) == "PlumeSplitScreenType", len(names) == entry_count,
              rocks == {index: name.replace("_", "") for index, name in enumerate(names)}]
    checks.extend(enums.value(ref, name) == index for index, name in enumerate(names))
    return all(checks) and len(checks) == 3 + entry_count


def test_debug_draw_port_mapping():
    # DebugDraw DI(09.19.10 PU8g2): 칸 하나를 옮기고 생략된 태그는 UE 기본값 0이다. uint32 아닌 값·모르는 칸은
    # ConvertError다. 지속 원기둥 축 enum은 UE 항목 차례가 Plume enum 테이블의 값과 같다.
    cls = "NiagaraDataInterfaceDebugDraw"
    ref = array_di(cls)
    line_count = 4096

    def read(props):
        document, _, luts = curve_graph(props, cls, ref)
        entry = document["version"]["portDefaults"][0]
        return None if luts or entry["class"] != "DebugDrawPort" else entry["properties"]

    rocks = load_rocks_enums(ENGINE)["PlumeOrientationAxis"]
    names = ue2plume.NATIVE_ENUMS["ENiagaraOrientationAxis"]
    enums = Enums(None, ENGINE)
    axis = "/Script/Niagara.ENiagaraOrientationAxis"
    checks = [
        read({}) == {"overrideMaxLineInstances": 0},
        read({"OverrideMaxLineInstances": line_count}) == {"overrideMaxLineInstances": line_count},
        curve_fails({"OverrideMaxLineInstances": -1}, "is not a uint32", cls, ref),
        curve_fails({"OverrideMaxLineInstances": 1 << 32}, "is not a uint32", cls, ref),
        curve_fails({"OverrideMaxLineInstances": True}, "is not a uint32", cls, ref),
        curve_fails({"Other": 1}, "unknown NiagaraDataInterfaceDebugDraw fields", cls, ref),
        ue2plume.rocks_type(axis) == "PlumeOrientationAxis",
        names == ["XAxis", "YAxis", "ZAxis"],
        rocks == {index: name for index, name in enumerate(names)},
    ]
    checks.extend(enums.value(axis, name) == index for index, name in enumerate(names))
    return all(checks)


def test_debug_draw_specifiers():
    # 지속 DebugDraw 호출(09.19.10 PU8g2): Identifier 값을 옮기고(None은 빈 글), 저장된 CompilerTagKey는 옮기지
    # 않고 경고 하나를 남긴다(번역이 더하는 key — UE도 저장하지 않는다).
    cls = "NiagaraDataInterfaceDebugDraw"
    ref = array_di(cls)

    def convert_call(specifiers):
        call = node("NiagaraNodeFunctionCall", "Call",
                    [pin("DebugDrawInterface", "in", ref, links=[f"{INPUT}.Draw"]), pin("Center", "in", VEC3)],
                    {"Signature": {"Name": "DrawSpherePersistent", "FunctionVersion": 6}, "FunctionScript": {},
                     "FunctionDisplayName": "Call", "FunctionSpecifiers": specifiers})
        nodes = [curve_input(INPUT, "Di", ref, "Draw"), call]
        graph = {"class": "NiagaraGraph", "name": "NiagaraGraph_0", "outer": SOURCE_OUTER,
                 "props": {"Nodes": [{"ref": f"{GRAPH_OUTER}.{item['name']}"} for item in nodes]}}
        warnings = []
        text, _, _ = convert({"engine": ENGINE, "content": None,
                              "ue_exports": [graph, *nodes, curve_di(INPUT, "Di", {}, cls)], "source": SOURCE,
                              "path": PATH, "role": "Module", "asset_id": ZERO_GUID, "version_id": ZERO_GUID,
                              "properties": {}, "header": [], "warnings": warnings})
        document = json.loads("".join(line for line in text.splitlines(True) if not line.startswith("//")))
        return find(document, "Call")["properties"]["value"], warnings

    named, named_warnings = convert_call([["Identifier", "Ring"]])
    empty, empty_warnings = convert_call([["Identifier", "None"]])
    stored, stored_warnings = convert_call([["Identifier", "Ring"], ["CompilerTagKey", "Module.Ring"]])
    return (named["specifiers"] == [{"key": "Identifier", "value": "Ring"}] and not named_warnings
            and named["portType"] == "DebugDrawPort" and named["functionVersion"] == 6
            and empty["specifiers"] == [{"key": "Identifier", "value": ""}] and not empty_warnings
            and stored["specifiers"] == [{"key": "Identifier", "value": "Ring"}]
            and len(stored_warnings) == 1 and "CompilerTagKey" in stored_warnings[0])


COLLISION_DI_CLASS = "NiagaraDataInterfaceCollisionQuery"
COLLISION_DI = f"/Script/Niagara.{COLLISION_DI_CLASS}"
COLLISION_CHANNEL = "/Script/Engine.ECollisionChannel"
POSITION = "/Script/Niagara.NiagaraPosition"


def collision_call(function, version, extra_pins=(), position=POSITION, start_default="", start_auto="",
                   position_links=()):
    """CollisionQuery 포트 호출 노드(9.22.2 PU8g5c): 멤버 핀·위치 입력 둘·채널·위치 출력 하나와 extra_pins."""
    start = pin("TraceStartWorld", "in", position, default=start_default)
    start["autoDefault"] = start_auto
    end = pin("TraceEndWorld", "in", position)
    end["autoDefault"] = ""
    pins = [pin("CollisionQuery", "in", COLLISION_DI, links=[f"{INPUT}.Query"]), start, end,
            pin("TraceChannel", "in", COLLISION_CHANNEL, default="ECC_Visibility"), *extra_pins,
            pin("CollisionPosWorld", "out", position, links=position_links)]
    for item in pins:
        # UE 함수 호출 핀에는 Guid가 없다(PUD387 — 이름으로 짝짓는다).
        item["persistent"] = ue2plume.ZERO_PERSISTENT
    signature = {"Name": function}
    if version:
        signature["FunctionVersion"] = version
    return node("NiagaraNodeFunctionCall", "Call", pins,
                {"Signature": signature, "FunctionScript": {}, "FunctionDisplayName": "Call"})


def collision_run(call_node, props=None):
    return run([curve_input(INPUT, "Di", COLLISION_DI, "Query"), call_node],
               [curve_di(INPUT, "Di", props or {}, COLLISION_DI_CLASS)])


def collision_raises(call_node, text, props=None):
    return raises([curve_input(INPUT, "Di", COLLISION_DI, "Query"), call_node], text,
                  [curve_di(INPUT, "Di", props or {}, COLLISION_DI_CLASS)])


def test_collision_query_port_mapping():
    # CollisionQuery DI(9.22.7 PU8g5c): 칸 없는 포트로 옮긴다(모르는 칸은 ConvertError). 두 CPU 함수의 이름·판은
    # 그대로이고 채널 핀은 PlumeCollisionChannel이다. GPU 함수는 "unknown function" ConvertError다.
    document = collision_run(collision_call("PerformCollisionQuerySyncCPU", 6))
    value = find(document, "Call")["properties"]["value"]
    entry = document["version"]["portDefaults"][0]
    inputs = {item["name"]: item["type"] for item in value["inputs"]}
    outputs = {item["name"]: item["type"] for item in value["outputs"]}
    asynchronous = find(collision_run(collision_call("PerformCollisionQueryAsyncCPU", 6)), "Call")
    gpu = ("QuerySceneDepthGPU", "QueryScenePartialDepthGPU", "QueryCustomDepthGPU", "QueryMeshDistanceFieldGPU",
           "IssueAsyncRayTraceGpu", "CreateAsyncRayTraceGpu", "ReserveAsyncRayTraceGpu", "ReadAsyncRayTraceGpu")
    checks = [
        entry["class"] == "CollisionQueryPort", entry["properties"] == {},
        value["portType"] == "CollisionQueryPort", value["function"] == "PerformCollisionQuerySyncCPU",
        value["functionVersion"] == 6, inputs["TraceChannel"] == "PlumeCollisionChannel",
        inputs["TraceStartWorld"] == "position", outputs["CollisionPosWorld"] == "position",
        asynchronous["properties"]["value"]["function"] == "PerformCollisionQueryAsyncCPU",
        collision_raises(collision_call("PerformCollisionQuerySyncCPU", 6), "unknown NiagaraDataInterfaceCollisionQuery "
                         "fields", {"Other": 1}),
    ]
    checks.extend(collision_raises(collision_call(name, 6), f"CollisionQuery function {name} runs on the GPU only")
                  for name in gpu)
    # 두 CPU 함수도 GPU 함수도 아닌 이름은 GPU 문구가 아니라 모르는 함수다.
    checks.append(collision_raises(collision_call("PerformCollisionQuery", 6),
                                   "unknown CollisionQuery function PerformCollisionQuery"))
    return all(checks) and len(checks) == 10 + len(gpu) + 1


MOUSE_DI_CLASS = "NiagaraDataInterfaceMousePosition"
# UE 예제 플러그인의 스크립트 경로다(ExampleCustomDataInterface — 변환기는 클래스 이름만 본다).
MOUSE_DI = f"/Script/ExampleCustomDataInterface.{MOUSE_DI_CLASS}"


def mouse_call(function, version=0):
    """MousePosition 포트 호출 노드(9.23.4 PU8h2): 멤버 핀·Normalized 입력·PosX/PosY 출력."""
    pins = [pin("MousePosition", "in", MOUSE_DI, links=[f"{INPUT}.Mouse"]), pin("Normalized", "in", BOOL),
            pin("PosX", "out", FLOAT), pin("PosY", "out", FLOAT)]
    for item in pins:
        item["persistent"] = ue2plume.ZERO_PERSISTENT
    signature = {"Name": function}
    if version:
        signature["FunctionVersion"] = version
    return node("NiagaraNodeFunctionCall", "Call", pins,
                {"Signature": signature, "FunctionScript": {}, "FunctionDisplayName": "Call"})


def mouse_nodes(function, version=0):
    return [curve_input(INPUT, "Di", MOUSE_DI, "Mouse"), mouse_call(function, version)]


def test_mouse_position_port_mapping():
    # MousePosition DI(9.23.4 PU8h2 — UE 예제 플러그인): 칸 없는 포트로 옮긴다(모르는 칸은 ConvertError).
    # 함수 GetMousePosition은 이름·판 0 그대로, 핀은 bool 입력 하나·float 출력 둘이다. 다른 함수 이름과
    # 0이 아닌 판은 ConvertError다(조용한 대체 금지 — PUD350).
    document = run(mouse_nodes("GetMousePosition"), [curve_di(INPUT, "Di", {}, MOUSE_DI_CLASS)])
    value = find(document, "Call")["properties"]["value"]
    entry = document["version"]["portDefaults"][0]
    inputs = {item["name"]: item["type"] for item in value["inputs"]}
    outputs = {item["name"]: item["type"] for item in value["outputs"]}
    checks = [
        ue2plume.DATA_PORTS[MOUSE_DI_CLASS] == "MousePositionPort",
        MOUSE_DI_CLASS not in ue2plume.BLOCKED_PORTS,
        entry["class"] == "MousePositionPort", entry["properties"] == {},
        value["portType"] == "MousePositionPort", value["function"] == "GetMousePosition",
        "functionVersion" not in value, inputs["Normalized"] == "bool",
        outputs["PosX"] == "float", outputs["PosY"] == "float",
        raises(mouse_nodes("GetMousePosition"), "unknown NiagaraDataInterfaceMousePosition fields",
               [curve_di(INPUT, "Di", {"Other": 1}, MOUSE_DI_CLASS)]),
        raises(mouse_nodes("GetMousePos"), "unknown MousePosition function GetMousePos",
               [curve_di(INPUT, "Di", {}, MOUSE_DI_CLASS)]),
        raises(mouse_nodes("GetMousePosition", 1), "MousePosition function version 1 is not 0",
               [curve_di(INPUT, "Di", {}, MOUSE_DI_CLASS)]),
    ]
    return all(checks) and len(checks) == 13


def test_collision_channel_enum():
    # 채널 enum(9.22.3·9.22.7 PU8g5c): UE ECollisionChannel 0–63은 ECC_를 뗀 Rocks 이름과 값이 같다.
    # ECC_OverlapAll_Deprecated·ECC_MAX와 범위 밖 정수(static switch 기본값)는 ConvertError다.
    rocks = load_rocks_enums(ENGINE)["PlumeCollisionChannel"]
    names = ue2plume.NATIVE_ENUMS["ECollisionChannel"]
    enums = Enums(None, ENGINE)
    channel_count = 64
    checks = [ue2plume.rocks_type(COLLISION_CHANNEL) == "PlumeCollisionChannel", len(names) == channel_count,
              rocks == {index: name.removeprefix("ECC_") for index, name in enumerate(names)},
              names[3] == "ECC_Visibility", names[63] == "ECC_GameTraceChannel50"]
    checks.extend(enums.value(COLLISION_CHANNEL, name) == index for index, name in enumerate(names))
    for unmapped in ("ECC_OverlapAll_Deprecated", "ECC_MAX"):
        try:
            enums.value(COLLISION_CHANNEL, unmapped)
            checks.append(False)
        except ConvertError as error:
            checks.append(f"ECollisionChannel value {unmapped} has no Rocks collision channel" in str(error))
    call = collision_call("PerformCollisionQuerySyncCPU", 6)
    channel = next(item for item in call["pins"] if item["name"] == "TraceChannel")
    channel["default"] = "ECC_OverlapAll_Deprecated"
    checks.append(collision_raises(call, "ECollisionChannel value ECC_OverlapAll_Deprecated has no Rocks"))
    default = find(collision_run(collision_call("PerformCollisionQuerySyncCPU", 6)), "Call")
    channel_value = default["inputDefaults"]["TraceChannel"]["value"]["value"]
    checks.append(base64.b64decode(channel_value) == struct.pack("<i", 3))

    def static_switch(value):
        variable = {"class": "NiagaraScriptVariable", "name": "Channel", "outer": SOURCE_OUTER,
                    "props": {"bIsStaticSwitch": True, "StaticSwitchDefaultValue": value,
                              "Variable": {"name": "Channel", "type": type_ref(COLLISION_CHANNEL)}}}
        return [curve_input(INPUT, "Di", COLLISION_DI, "Query"), collision_call("PerformCollisionQuerySyncCPU", 6)], \
            [curve_di(INPUT, "Di", {}, COLLISION_DI_CLASS), variable]

    in_range_nodes, in_range_extra = static_switch(63)
    run(in_range_nodes, in_range_extra)
    for value in (64, -1):
        nodes, extra = static_switch(value)
        checks.append(raises(nodes, f"ECollisionChannel value {value} has no Rocks collision channel", extra))
    # static switch 케이스 핀 이름은 UE 표시 이름이다: DisplayName이 있는 여덟은 그 글, 나머지는
    # NameToDisplayString(항목 이름). 프로젝트가 이름 붙인 게임 채널과 DisplayName 대신 쓴 항목 이름은 모른다.
    cases = (("Visibility", "Visibility"), ("WorldStatic", "WorldStatic"),
             ("ECC Engine Trace Channel 1", "EngineTraceChannel1"), ("ECC Game Trace Channel 50", "GameTraceChannel50"))
    checks.extend(enums.case_name(COLLISION_CHANNEL, display) == rocks_name for display, rocks_name in cases)
    for unknown in ("ECC Visibility", "My Projectile Channel"):
        try:
            enums.case_name(COLLISION_CHANNEL, unknown)
            checks.append(False)
        except ConvertError as error:
            checks.append(f"unknown enum case {unknown!r}" in str(error))
    return all(checks) and len(checks) == 5 + channel_count + 2 + 2 + 2 + len(cases) + 2


def test_collision_query_old_versions():
    # 판 올리기(9.22.2 PU8g5c): 판 4 전 vec3 위치 핀은 연결·고친 값이 없으면 position 핀이 되고(값은 새 핀 기본값),
    # 있으면 ConvertError다(PUD387). 판 0·1·3의 빠진 핀(SkipTrace·CollisionMaterialIndex·TraceComplex)은 컴파일러
    # 판 올리기가 더하므로 변환은 있는 핀만 옮긴다. 판 4 이상은 그대로다.
    function = "PerformCollisionQuerySyncCPU"

    def types(call_node):
        value = find(collision_run(call_node), "Call")["properties"]["value"]
        return ({item["name"]: item["type"] for item in value["inputs"]},
                {item["name"]: item["type"] for item in value["outputs"]}, value)

    checks = []
    for version in (0, 1, 3):
        inputs, outputs, value = types(collision_call(function, version, position=VEC3))
        checks += [inputs["TraceStartWorld"] == "position", inputs["TraceEndWorld"] == "position",
                   outputs["CollisionPosWorld"] == "position", value.get("functionVersion", 0) == version]
    skip = pin("SkipTrace", "in", BOOL)
    inputs, _, value = types(collision_call(function, 1, [skip], position=VEC3))
    checks += [inputs["SkipTrace"] == "bool", value["functionVersion"] == 1]
    inputs, outputs, _ = types(collision_call(function, 4))
    checks += [inputs["TraceStartWorld"] == "position", outputs["CollisionPosWorld"] == "position"]
    checks.append(collision_raises(collision_call(function, 3, position=VEC3, start_default="1,2,3",
                                                  start_auto="0,0,0"),
                                   "vec3 input 'TraceStartWorld' with a set value"))
    checks.append(collision_raises(collision_call(function, 0, position=VEC3, position_links=["Other.In"]),
                                   "vec3 output 'CollisionPosWorld' with a link"))
    # 판 4 이상의 vec3 핀은 판 올리기 규칙이 아니다(원본 오류 — 컴파일이 타입 다름을 알린다).
    inputs, _, _ = types(collision_call(function, 4, position=VEC3))
    checks.append(inputs["TraceStartWorld"] == "vec3")
    # Guid·orphan 핀은 UE가 이름으로 짝짓지 않으므로 짐작하지 않는다(PUD387).
    for marks in ({"persistent": "C" * 32}, {"bits": ue2plume.PIN_ORPHANED}):
        call = collision_call(function, 3, position=VEC3)
        next(item for item in call["pins"] if item["name"] == "TraceEndWorld").update(marks)
        checks.append(collision_raises(call, "vec3 input 'TraceEndWorld' that is orphaned or has a pin Guid"))
    return all(checks) and len(checks) == 12 + 2 + 2 + 3 + 2


STATIC_MESH_DI_CLASS = "NiagaraDataInterfaceStaticMesh"
STATIC_MESH_DI = f"/Script/Niagara.{STATIC_MESH_DI_CLASS}"
STATIC_MESH_PATH = "/Game/Meshes/Rock.Rock"


def test_static_mesh_port_mapping():
    # StaticMesh DI(9.20.12 PU8g3d): 칸을 옮기고 생략된 태그는 UE 기본값(Default, 참·거짓·거짓, LOD 0, instance −1,
    # 빈 목록·binding)이다. 메시 경로는 ConvertError(PUD360), 빈 참조는 칸을 내지 않는다. 레벨 Actor 참조는 Warning
    # 뒤 비우고, Transient 칸은 무시한다. 모르는 칸·enum·타입이 다른 값은 ConvertError다.
    cls, ref = STATIC_MESH_DI_CLASS, STATIC_MESH_DI

    def read(props):
        document, warnings, luts = curve_graph(props, cls, ref)
        entry = document["version"]["portDefaults"][0]
        return (None if luts or entry["class"] != "StaticMeshPort" else entry["properties"]), warnings

    def fails(props, text):
        return curve_fails(props, text, cls, ref)

    def binding(name, type_ref):
        parameter = {"name": name}
        if type_ref is not None:
            parameter["type"] = {"ClassStructOrEnum": {"ref": type_ref}}
        return {"_struct": "NiagaraUserParameterBinding", "Parameter": parameter}

    defaults = {"sourceMode": "Default", "sectionFilter": {"allowedMaterialSlots": []},
                "captureTransformsPerFrame": True, "usePhysicsBodyVelocity": False,
                "allowSamplingFromStreamingLods": False, "lodIndex": 0, "instanceIndex": -1,
                "lodIndexUserParameter": {"name": ""}, "meshParameterBinding": {"name": ""}, "filteredSockets": []}
    written = {"SourceMode": "ENDIStaticMesh_SourceMode::MeshParameterBinding",
               "SectionFilter": {"_struct": "NDIStaticMeshSectionFilter", "AllowedMaterialSlots": [1, 3]},
               "bCaptureTransformsPerFrame": False, "bUsePhysicsBodyVelocity": True,
               "bAllowSamplingFromStreamingLODs": True, "LODIndex": -2, "InstanceIndex": 4,
               "LODIndexUserParameter": binding("User.Lod", INT),
               "MeshParameterBinding": binding("User.Mesh", "/Script/Engine.StaticMeshComponent"),
               "FilteredSockets": ["Muzzle", "None"]}
    default_values, default_warnings = read({})
    written_values, written_warnings = read(written)
    # 빈 참조(태그가 있어도 빈 경로)는 옮길 값이 없다. Transient 칸은 저장 값이 아니라 무시한다.
    empty_values, empty_warnings = read({"PreviewMesh": "", "DefaultMesh": {"ref": ""}, "SoftSourceActor": "None.None",
                                         "Source_DEPRECATED": {"ref": ""}, "SourceComponent": {"ref": ""},
                                         "ChangeId": 3})
    actor_values, actor_warnings = read({"SoftSourceActor": "/Game/Maps/Level.Level:PersistentLevel.Rock_1"})
    legacy_values, legacy_warnings = read({"Source_DEPRECATED": {"ref": "Level.PersistentLevel.Rock_1"}})
    modes = ("Default", "Source", "AttachParent", "DefaultMeshOnly", "MeshParameterBinding")
    checks = [
        default_values == defaults and not default_warnings,
        written_values == {"sourceMode": "MeshParameterBinding", "sectionFilter": {"allowedMaterialSlots": [1, 3]},
                           "captureTransformsPerFrame": False, "usePhysicsBodyVelocity": True,
                           "allowSamplingFromStreamingLods": True, "lodIndex": -2, "instanceIndex": 4,
                           "lodIndexUserParameter": {"name": "User.Lod"},
                           "meshParameterBinding": {"name": "User.Mesh"}, "filteredSockets": ["Muzzle", ""]}
        and not written_warnings,
        empty_values == defaults and not empty_warnings,
        actor_values == defaults and len(actor_warnings) == 1
        and "SoftSourceActor" in actor_warnings[0] and "is a level reference" in actor_warnings[0],
        legacy_values == defaults and len(legacy_warnings) == 1 and "Source_DEPRECATED" in legacy_warnings[0],
        # binding 타입 칸이 없으면 UE 생성자 타입이다. 메시 binding은 편집기가 고른 매개변수 타입을 따른다.
        read({"LODIndexUserParameter": binding("User.Lod", None)})[0]["lodIndexUserParameter"] == {"name": "User.Lod"},
        read({"MeshParameterBinding": binding("User.Actor", "/Script/Engine.Actor")})[0]["meshParameterBinding"]
        == {"name": "User.Actor"},
        fails({"LODIndexUserParameter": binding("User.Lod", "/Script/Niagara.NiagaraFloat")}, "is not int"),
        fails({"MeshParameterBinding": {"_struct": "NiagaraVariable"}}, "not a NiagaraUserParameterBinding"),
        fails({"PreviewMesh": STATIC_MESH_PATH}, "mesh references are converted with systems, PU20"),
        fails({"PreviewMesh": {"softIndex": 0}}, "mesh references are converted with systems, PU20"),
        fails({"DefaultMesh": {"ref": STATIC_MESH_PATH}}, "mesh references are converted with systems, PU20"),
        fails({"DefaultMesh": 3}, "is not an object reference"),
        fails({"SourceMode": "ENDIStaticMesh_SourceMode::Bogus"}, "has no Rocks value"),
        fails({"SectionFilter": {"_struct": "NDIStaticMeshSectionFilter", "Banned": [1]}},
              "not a NDIStaticMeshSectionFilter"),
        fails({"SectionFilter": {"AllowedMaterialSlots": [1]}}, "not a NDIStaticMeshSectionFilter"),
        fails({"SectionFilter": {"_struct": "NDIStaticMeshSectionFilter", "AllowedMaterialSlots": [1 << 31]}},
              "AllowedMaterialSlots[0]"),
        fails({"bCaptureTransformsPerFrame": 1}, "is not a bool"),
        fails({"LODIndex": 1 << 31}, "LODIndex"),
        fails({"InstanceIndex": True}, "InstanceIndex"),
        fails({"FilteredSockets": [3]}, "not an array of names"),
        fails({"Other": 1}, "unknown NiagaraDataInterfaceStaticMesh fields"),
    ]
    checks.extend(read({"SourceMode": f"ENDIStaticMesh_SourceMode::{mode}"})[0]["sourceMode"] == mode
                  for mode in modes)
    return all(checks)


NIAGARA_ID = "/Script/Niagara.NiagaraID"


def test_id_defaults():
    # NiagaraID 핀 타입 → id(9.20.12 PU8g3d — StaticMeshLocation의 Particles.RibbonID). 기본값 글은 UE
    # FNiagaraEditorNiagaraIDTypeUtilities 규칙이다: "0"은 기본 ID(−1, −1), 아니면 ","로 나눈(빈 조각 버림) 두 int32.
    # 조각 수가 다르거나 int가 아니면 ConvertError다(UE는 값을 두지 않는다).
    def value(text):
        return struct.unpack("<2i", ue2plume.parse_default(text, "id"))

    def fails(text):
        try:
            ue2plume.parse_default(text, "id")
        except ConvertError:
            return True
        return False

    def map_set_default(text):
        nodes = [map_input(), node("NiagaraNodeParameterMapSet", "Set", [
            pin("Source", "in", MAP, links=[f"{INPUT}.InputMap"]), pin("Particles.RibbonID", "in", NIAGARA_ID,
                                                                       default=text),
            pin("Dest", "out", MAP)]),
            node("NiagaraNodeOutput", "Out", [pin("ParameterMap", "in", MAP, links=["Set.Dest"])],
                 {"Outputs": [], "ScriptType": "ENiagaraScriptUsage::Module"})]
        value = find(run(nodes), "Set")["inputDefaults"]["Particles.RibbonID"]["value"]["value"]
        return base64.b64decode(value)

    # 연결되지 않은 핀의 빈 기본값 글은 타입 0이다. id는 int32 둘(8 byte)이다(리뷰 — 성분 하나로 4 byte가 나왔다).
    return (map_set_default("") == bytes(8) and map_set_default("3,9") == struct.pack("<2i", 3, 9)
            and ue2plume.rocks_type(NIAGARA_ID) == "id"
            and value("0") == (-1, -1) and value("-1,-1") == (-1, -1) and value("3,9") == (3, 9)
            and value(" 3,9") == (3, 9) and value("3,,9") == (3, 9) and ue2plume.parse_default("", "id") is None
            and fails("1,2,3") and fails("5") and fails("x,1") and fails("1,2147483648"))


def test_static_mesh_library_enums():
    # 정적·스켈레탈 메시 모듈 enum 여섯(9.20.12 PU8g3d): UE 타입 → Plume 라이브러리 enum, 값은 UE 표 차례 번호다.
    rocks = load_rocks_enums(ENGINE)
    expected = {
        "ENiagara_StaticSamplingMode": ("PlumeStaticMeshSamplingMode", ["Triangles", "Sockets", "Vertices"]),
        "ENiagara_StaticSocketMode": ("PlumeStaticMeshSocketMode", ["RandomAllSockets", "RandomFilteredSockets",
                                                                     "DirectAllSockets", "DirectFilteredSockets"]),
        "ENiagara_StaticTriangleMode": ("PlumeStaticMeshTriangleMode", ["RandomAllTriangles", "RandomSectionFilter",
                                                                         "DirectAllTriangles",
                                                                         "DirectSectionFilter"]),
        "ENiagara_StaticVertexMode": ("PlumeStaticMeshVertexMode", ["RandomVertex", "DirectVertex"]),
        "ENiagaraSkelMeshPositionSamplingMode": ("PlumeSkeletalMeshPositionSamplingMode",
                                                 ["ApplyRigid", "ApplySoft", "Output"]),
        "ENiagaraSkelMeshTransforms": ("PlumeSkeletalMeshTransforms",
                                       ["Simulation", "World", "Local", "SampledMesh", "MeshParticle"]),
    }
    checks = []
    for ue, (plume, names) in expected.items():
        checks.append(ue2plume.rocks_type(f"/Niagara/Enums/{ue}.{ue}") == plume)
        checks.append(rocks[plume] == dict(enumerate(names)))
    return all(checks) and len(checks) == 2 * len(expected)


STATIC_MESH_PORT_PRIVATE = ENGINE / "Source" / "Runtime" / "EnginePlume" / "Private"


def test_static_mesh_tables_match_engine():
    # 변환기 표가 엔진 표와 맞는다(리뷰 — 이름 오타는 알림만 조용히 사라지게 한다): 판 0 이름 표는
    # StaticMeshPortDesc.cpp VersionZeroRenames와 같고, PUD349·VC 필터 밖 이름은 모두 서술 함수 이름이다.
    names_source = (STATIC_MESH_PORT_PRIVATE / "StaticMeshPortNames.h").read_text(encoding="utf-8")
    constants = dict(re.findall(r'inline constexpr StringView (\w+) =\s*"(\w+)";', names_source))
    desc = (STATIC_MESH_PORT_PRIVATE / "StaticMeshPortDesc.cpp").read_text(encoding="utf-8")
    table = desc.split("VersionZeroRenames[] = {", 1)[1].split("};", 1)[0]
    renames = {old: constants[new] for old, new in re.findall(r'\{"(\w+)", names::(\w+)\}', table)}
    functions = set(constants.values()) - {constants["Type"], constants["MemberPin"]}
    return (renames == ue2plume.STATIC_MESH_V0_RENAMES and len(renames) == 15
            and ue2plume.STATIC_MESH_PUD349_FUNCTIONS <= functions
            and set(ue2plume.STATIC_MESH_V0_RENAMES.values()) <= functions
            and not set(ue2plume.STATIC_MESH_VC_FILTER_FUNCTIONS) & functions)


def test_static_mesh_call_notes():
    # StaticMesh 호출 알림(9.20.12 PU8g3d): PUD349 함수를 부르는 스크립트마다 warnings 한 줄(판 올리기 뒤 이름,
    # 정렬), VC 필터 함수는 호출마다 한 줄이다. 판 0의 옛 이름은 판 올리기 이름으로 본다(RandomSection은 판 0에서만
    # DeprecatedRandomSection — 지금 RandomSection은 PUD349 함수가 아니다).
    cls, ref = STATIC_MESH_DI_CLASS, STATIC_MESH_DI

    def convert_calls(signatures):
        calls = [node("NiagaraNodeFunctionCall", f"Call{index}",
                      [pin("StaticMesh", "in", ref, links=[f"{INPUT}.Mesh"]), pin("Out", "out", INT)],
                      {"Signature": signature, "FunctionScript": {}, "FunctionDisplayName": f"Call{index}"})
                 for index, signature in enumerate(signatures)]
        nodes = [curve_input(INPUT, "Di", ref, "Mesh"), *calls]
        graph = {"class": "NiagaraGraph", "name": "NiagaraGraph_0", "outer": SOURCE_OUTER,
                 "props": {"Nodes": [{"ref": f"{GRAPH_OUTER}.{item['name']}"} for item in nodes]}}
        warnings = []
        text, _, _ = convert({"engine": ENGINE, "content": None,
                              "ue_exports": [graph, *nodes, curve_di(INPUT, "Di", {}, cls)], "source": SOURCE,
                              "path": PATH, "role": "Module", "asset_id": ZERO_GUID, "version_id": ZERO_GUID,
                              "properties": {}, "header": [], "warnings": warnings})
        convert_calls.document = json.loads("".join(line for line in text.splitlines(True)
                                                    if not line.startswith("//")))
        return warnings

    latest = 4
    plain = convert_calls([{"Name": "GetVertexCount", "FunctionVersion": latest},
                           {"Name": "RandomSection", "FunctionVersion": latest}])
    fixed = convert_calls([{"Name": "GetVertexWS", "FunctionVersion": latest},
                           {"Name": "GetSectionTriangleAt", "FunctionVersion": latest},
                           {"Name": "GetVertexWS", "FunctionVersion": latest}])
    old = convert_calls([{"Name": "RandomSection"}, {"Name": "GetTriPositionWS"}, {"Name": "GetTriPosition"}])
    color = convert_calls([{"Name": "RandomTriCoordUsingVertexColorFilter"},
                           {"Name": "DeprecatedRandomTriCoordUsingVertexColorFilter", "FunctionVersion": latest}])
    # GetInstanceIndex(UE 서명 없음 — 옛 그래프에만 있음)는 경고 없이 그대로 옮긴다(컴파일이 "모르는 함수" — PUD353).
    instance = convert_calls([{"Name": "GetInstanceIndex", "FunctionVersion": latest}])
    instance_call = find(convert_calls.document, "Call0")["properties"]["value"]
    pud349 = "calls functions whose results differ from Unreal by design (Plume PUD349)"
    vc = "has no implementation in Unreal (neither CPU nor GPU); the call is an unknown function"
    return (not plain and not instance and instance_call["function"] == "GetInstanceIndex"
            and instance_call["portType"] == "StaticMeshPort" and instance_call["functionVersion"] == latest
            and fixed == [f"{PATH}: {pud349}: GetSectionTriangleAt, GetVertexWS"]
            and old == [f"{PATH}: {pud349}: DeprecatedGetTriPositionWS, DeprecatedRandomSection"]
            and len(color) == 2 and all(vc in line for line in color)
            and "RandomTriCoordUsingVertexColorFilter" in color[0])


SKELETAL_MESH_DI_CLASS = "NiagaraDataInterfaceSkeletalMesh"
SKELETAL_MESH_DI = f"/Script/Niagara.{SKELETAL_MESH_DI_CLASS}"
SKELETAL_MESH_PATH = "/Game/Characters/Hero.Hero"
UOBJECT = "/Script/CoreUObject.Object"


def user_binding(name, type_ref):
    parameter = {"name": name}
    if type_ref is not None:
        parameter["type"] = {"ClassStructOrEnum": {"ref": type_ref}}
    return {"_struct": "NiagaraUserParameterBinding", "Parameter": parameter}


def test_skeletal_mesh_port_mapping():
    # SkeletalMesh DI(9.21.11 PU8g4e): 칸을 선언 차례로 옮기고 생략된 태그는 UE 기본값(Default, SkinOnTheFly, 빈
    # 목록·binding, LOD −1, 제외 뼈 "root"·꺼짐, UV 셋 0, 참·참)이다. 메시 경로는 ConvertError(PUD360), 빈 참조와 빈
    # 컴포넌트 class는 칸을 내지 않는다. 레벨 Actor 참조는 Warning 뒤 비우고 Transient 칸은 무시한다. SkinningMode
    # Invalid(PUD369)·모르는 class·칸·enum·타입이 다른 값은 ConvertError다.
    cls, ref = SKELETAL_MESH_DI_CLASS, SKELETAL_MESH_DI

    def read(props):
        document, warnings, luts = curve_graph(props, cls, ref)
        entry = document["version"]["portDefaults"][0]
        return (None if luts or entry["class"] != "SkeletalMeshPort" else entry["properties"]), warnings

    def fails(props, text):
        return curve_fails(props, text, cls, ref)

    defaults = {"sourceMode": "Default", "componentTags": [], "meshUserParameter": {"name": ""},
                "skinningMode": "SkinOnTheFly", "samplingRegions": [], "wholeMeshLod": -1, "filteredBones": [],
                "filteredSockets": [], "excludeBoneName": "root", "excludeBone": False, "uvSetIndex": 0,
                "requireCurrentFrameData": True, "readDeformedGeometry": True}
    written = {"SourceMode": "ENDISkeletalMesh_SourceMode::ChildrenOnly", "ComponentTags": ["Hero", "None"],
               "OptionalComponentClass": {"ref": "/Script/Engine.PoseableMeshComponent"},
               "MeshUserParameter": user_binding("User.Hero", UOBJECT),
               "SkinningMode": "ENDISkeletalMesh_SkinningMode::PreSkin", "SamplingRegions": ["Body", "None"],
               "WholeMeshLOD": 2, "FilteredBones": ["spine", "None"], "FilteredSockets": ["Muzzle"],
               "ExcludeBoneName": "pelvis", "bExcludeBone": True, "UvSetIndex": 1, "bRequireCurrentFrameData": False,
               "bReadDeformedGeometry": False}
    default_values, default_warnings = read({})
    written_values, written_warnings = read(written)
    empty_values, empty_warnings = read({"PreviewMesh": "", "DefaultMesh": {"ref": ""}, "SoftSourceActor": "None.None",
                                         "Source_DEPRECATED": {"ref": ""}, "SourceComponent": {"ref": ""},
                                         "OptionalComponentClass": {"ref": ""}, "ChangeId": 3})
    actor_values, actor_warnings = read({"SoftSourceActor": "/Game/Maps/Level.Level:PersistentLevel.Hero_1"})
    legacy_values, legacy_warnings = read({"Source_DEPRECATED": {"ref": "Level.PersistentLevel.Hero_1"}})
    expected = {"sourceMode": "ChildrenOnly", "componentTags": ["Hero", ""],
                "optionalComponentClass": "PoseableMeshComponent", "meshUserParameter": {"name": "User.Hero"},
                "skinningMode": "PreSkin", "samplingRegions": ["Body", ""], "wholeMeshLod": 2,
                "filteredBones": ["spine", ""], "filteredSockets": ["Muzzle"], "excludeBoneName": "pelvis",
                "excludeBone": True, "uvSetIndex": 1, "requireCurrentFrameData": False, "readDeformedGeometry": False}
    modes = ("Default", "Source", "AttachParent", "DefaultMeshOnly", "ChildrenOnly")
    classes = {"/Script/Engine.SkeletalMeshComponent": "SkeletalMeshComponent",
               "/Script/Engine.PoseableMeshComponent": "PoseableMeshComponent",
               "/Script/Engine.SkinnedMeshComponent": "SkinnedMeshComponent"}
    checks = [
        default_values == defaults and list(default_values) == list(defaults) and not default_warnings,
        written_values == expected and list(written_values) == list(expected) and not written_warnings,
        empty_values == defaults and not empty_warnings,
        actor_values == defaults and len(actor_warnings) == 1
        and "SoftSourceActor" in actor_warnings[0] and "is a level reference" in actor_warnings[0],
        legacy_values == defaults and len(legacy_warnings) == 1 and "Source_DEPRECATED" in legacy_warnings[0],
        # 저장된 "None"은 빈 이름이다(UE NAME_None — 기본 "root"와 다른 값이라 저장된다).
        read({"ExcludeBoneName": "None"})[0]["excludeBoneName"] == "",
        # binding 타입 칸이 없으면 UE 생성자 타입(UObject)이다.
        read({"MeshUserParameter": user_binding("User.Hero", None)})[0]["meshUserParameter"] == {"name": "User.Hero"},
        read({"MeshUserParameter": user_binding("None", UOBJECT)})[0]["meshUserParameter"] == {"name": ""},
        fails({"MeshUserParameter": user_binding("User.Hero", "/Script/Engine.SkeletalMeshComponent")},
              "is not UObject"),
        fails({"MeshUserParameter": {"_struct": "NiagaraVariable"}}, "not a NiagaraUserParameterBinding"),
        fails({"PreviewMesh": SKELETAL_MESH_PATH}, "mesh references are converted with systems, PU20"),
        fails({"PreviewMesh": {"softIndex": 0}}, "mesh references are converted with systems, PU20"),
        fails({"DefaultMesh": {"ref": SKELETAL_MESH_PATH}}, "mesh references are converted with systems, PU20"),
        fails({"DefaultMesh": 3}, "is not an object reference"),
        fails({"SourceMode": "ENDISkeletalMesh_SourceMode::MeshParameterBinding"}, "has no Rocks value"),
        fails({"SkinningMode": "ENDISkeletalMesh_SkinningMode::Invalid"}, "SkinningMode"),
        fails({"OptionalComponentClass": {"ref": "/Script/Engine.StaticMeshComponent"}}, "has no Rocks class"),
        fails({"OptionalComponentClass": "/Script/Engine.SkeletalMeshComponent"}, "has no Rocks class"),
        fails({"OptionalComponentClass": 3}, "is not an object reference"),
        fails({"ComponentTags": "Hero"}, "ComponentTags: not an array of names"),
        fails({"SamplingRegions": [3]}, "SamplingRegions: not an array of names"),
        fails({"FilteredBones": [None]}, "FilteredBones: not an array of names"),
        fails({"FilteredSockets": [1]}, "FilteredSockets: not an array of names"),
        fails({"ExcludeBoneName": 3}, "is not a name"),
        fails({"bExcludeBone": 1}, "is not a bool"),
        fails({"bRequireCurrentFrameData": "true"}, "is not a bool"),
        fails({"bReadDeformedGeometry": 0}, "is not a bool"),
        fails({"WholeMeshLOD": 1 << 31}, "WholeMeshLOD"),
        fails({"UvSetIndex": True}, "UvSetIndex"),
        fails({"Other": 1}, "unknown NiagaraDataInterfaceSkeletalMesh fields"),
    ]
    # MergeId(모든 DI 기반 UNiagaraMergeable의 편집 전용 GUID — SkeletalMesh 함수 원본이 저장)는 옮기지 않는다.
    merge_id = {"_struct": "Guid", "A": 1, "B": 2, "C": 3, "D": 4}
    checks.append(read({"MergeId": merge_id}) == (defaults, []))
    checks.append(curve_graph({"MergeId": merge_id}, STATIC_MESH_DI_CLASS, STATIC_MESH_DI)[1] == [])
    checks.append(curve_graph({"MergeId": merge_id, "Seed": 3}, "NiagaraDataInterfaceCurlNoise",
                              "/Script/Niagara.NiagaraDataInterfaceCurlNoise")[0]["version"]["portDefaults"][0]
                  ["properties"] == {"seed": 3})
    checks.extend(read({"SourceMode": f"ENDISkeletalMesh_SourceMode::{mode}"})[0]["sourceMode"] == mode
                  for mode in modes)
    checks.extend(read({"SkinningMode": f"ENDISkeletalMesh_SkinningMode::{mode}"})[0]["skinningMode"] == mode
                  for mode in ("None", "SkinOnTheFly", "PreSkin"))
    checks.extend(read({"OptionalComponentClass": {"ref": path}})[0]["optionalComponentClass"] == name
                  for path, name in classes.items())
    return all(checks)


def test_skeletal_mesh_library_enums():
    # SkeletalMesh 원본이 쓰는 enum 열(9.21.11 PU8g4e): UE 타입 → Plume 라이브러리 enum, 값은 UE 표 차례 번호다.
    rocks = load_rocks_enums(ENGINE)
    expected = {
        "ENiagaraBoneSamplingMode": ("PlumeBoneSamplingMode", [
            "RandomFilteredBones", "RandomUnfilteredBones", "RandomAllBones", "DirectFilteredBones",
            "DirectUnfilteredBones", "DirectAllBones"]),
        "ENiagaraBoneSocketSamplingMode": ("PlumeBoneSocketSamplingMode", [
            "RandomFilteredBoneOrSockets", "DirectFilteredBoneOrSockets"]),
        "ENiagaraMeshTransforms": ("PlumeMeshTransforms", ["Simulation", "World", "Local", "Mesh"]),
        "ENiagaraSkelSamplingModeFull": ("PlumeSkeletalMeshSamplingModeFull", [
            "SkeletonBones", "SkeletonSockets", "SkeletonBonesAndSockets", "SurfaceTriangles", "SurfaceVertices"]),
        "ENiagaraSocketSamplingMode": ("PlumeSocketSamplingMode", ["RandomFilteredSockets", "DirectFilteredSockets"]),
        "ENiagaraTriangleSamplingMode": ("PlumeTriangleSamplingMode", [
            "RandomAllTriangles", "RandomSamplingRegions", "DirectAllTriangles", "DirectSamplingRegions"]),
        "ENiagaraVertexSamplingMode": ("PlumeVertexSamplingMode", [
            "RandomAllVertices", "RandomSamplingRegions", "DirectAllVertices", "DirectSamplingRegions"]),
        "ENiagaraSkeletalSpawning": ("PlumeSkeletalSpawning", ["Bones", "Sockets", "BonesAndSockets"]),
        "ENiagaraMeshSamplingMode": ("PlumeMeshSamplingMode", ["Random", "Direct"]),
        "ENiagaraMeshSurfaceSamplingMode": ("PlumeMeshSurfaceSamplingMode", ["Triangles", "Vertices"]),
    }
    checks = []
    for ue, (plume, names) in expected.items():
        checks.append(ue2plume.rocks_type(f"/Niagara/Enums/{ue}.{ue}") == plume)
        checks.append(rocks[plume] == dict(enumerate(names)))
    return all(checks) and len(checks) == 2 * len(expected)


def test_skeletal_mesh_tables_match_engine():
    # 변환기 표가 엔진 표와 맞는다: 판 < 1 이름 표는 SkeletalMeshPortDesc.cpp VersionZeroRenames와 같고, 판 < 2·< 3
    # 이름과 PUD368 이름은 모두 서술 함수 이름이며, 옛 이름 여섯은 서술에 없다(PUD370).
    names_source = (STATIC_MESH_PORT_PRIVATE / "SkeletalMeshPortNames.h").read_text(encoding="utf-8")
    constants = dict(re.findall(r'inline constexpr StringView (\w+) =\s*"(\w+)";', names_source))
    desc = (STATIC_MESH_PORT_PRIVATE / "SkeletalMeshPortDesc.cpp").read_text(encoding="utf-8")
    table = desc.split("VersionZeroRenames[] = {", 1)[1].split("};", 1)[0]
    renames = {old: constants[new] for old, new in re.findall(r'\{"(\w+)", skeletal_names::(\w+)\}', table)}
    functions = set(constants.values()) - {constants["Type"], constants["MemberPin"]}
    later = {**ue2plume.SKELETAL_MESH_V1_RENAMES, **ue2plume.SKELETAL_MESH_V2_RENAMES}
    return (renames == ue2plume.SKELETAL_MESH_V0_RENAMES and len(renames) == 8
            and ue2plume.SKELETAL_MESH_PUD368_FUNCTIONS <= functions
            and len(ue2plume.SKELETAL_MESH_PUD368_FUNCTIONS) == 35
            and set(ue2plume.SKELETAL_MESH_V0_RENAMES.values()) | set(later.values()) <= functions
            and not set(ue2plume.SKELETAL_MESH_DEPRECATED_FUNCTIONS) & functions
            and "RandomVertex" in functions and "GetFilteredSocketBone" not in functions)


def test_skeletal_mesh_call_notes():
    # SkeletalMesh 호출 알림(9.21.11 PU8g4e): PUD368 함수를 부르는 스크립트마다 warnings 한 줄(판 올리기 뒤 이름,
    # 정렬), 옛 이름 여섯은 호출마다 한 줄이다. 판 올리기 1–3은 차례로 닿는다(판 0 RandomVertex → RandomFilteredVertex,
    # 지금 판 RandomVertex는 PUD368 함수가 아니다). GPU 전용 함수는 경고 없이 그대로 옮긴다.
    cls, ref = SKELETAL_MESH_DI_CLASS, SKELETAL_MESH_DI

    def convert_calls(signatures):
        calls = [node("NiagaraNodeFunctionCall", f"Call{index}",
                      [pin("SkeletalMesh", "in", ref, links=[f"{INPUT}.Mesh"]), pin("Out", "out", INT)],
                      {"Signature": signature, "FunctionScript": {}, "FunctionDisplayName": f"Call{index}"})
                 for index, signature in enumerate(signatures)]
        nodes = [curve_input(INPUT, "Di", ref, "Mesh"), *calls]
        graph = {"class": "NiagaraGraph", "name": "NiagaraGraph_0", "outer": SOURCE_OUTER,
                 "props": {"Nodes": [{"ref": f"{GRAPH_OUTER}.{item['name']}"} for item in nodes]}}
        warnings = []
        text, _, _ = convert({"engine": ENGINE, "content": None,
                              "ue_exports": [graph, *nodes, curve_di(INPUT, "Di", {}, cls)], "source": SOURCE,
                              "path": PATH, "role": "Module", "asset_id": ZERO_GUID, "version_id": ZERO_GUID,
                              "properties": {}, "header": [], "warnings": warnings})
        convert_calls.document = json.loads("".join(line for line in text.splitlines(True)
                                                    if not line.startswith("//")))
        return warnings

    latest = 11
    plain = convert_calls([{"Name": "GetBoneCount", "FunctionVersion": latest},
                           {"Name": "RandomVertex", "FunctionVersion": latest},
                           {"Name": "GetTriangleCoordAtUV", "FunctionVersion": latest}])
    fixed = convert_calls([{"Name": "RandomBone", "FunctionVersion": latest},
                           {"Name": "GetVertexUV", "FunctionVersion": latest},
                           {"Name": "RandomBone", "FunctionVersion": latest}])
    old = convert_calls([{"Name": "RandomVertex"}, {"Name": "GetSpecificSocketBone"},
                         {"Name": "GetFilteredSocketBone", "FunctionVersion": 2},
                         {"Name": "GetFilteredSocketBone", "FunctionVersion": 3}])
    deprecated = convert_calls([{"Name": "GetTriPosition", "FunctionVersion": latest},
                                {"Name": "GetTriPositionVelocityAndNormalBinormalTangentWS"}])
    gpu = convert_calls([{"Name": "GetAdjacentTriangleIndex", "FunctionVersion": latest},
                         {"Name": "GetTriangleNeighbor", "FunctionVersion": latest}])
    gpu_call = find(convert_calls.document, "Call1")["properties"]["value"]
    pud368 = "calls functions whose results differ from Unreal by design (Plume PUD368)"
    stale = "which is deprecated in Unreal (use GetSkinnedTriangleData or GetSkinnedTriangleDataWS); " \
            "the call is an unknown function"
    return (not plain and not gpu and gpu_call["function"] == "GetTriangleNeighbor"
            and gpu_call["portType"] == "SkeletalMeshPort" and gpu_call["functionVersion"] == latest
            and fixed == [f"{PATH}: {pud368}: GetVertexUV, RandomBone"]
            and old == [f"{PATH}: {pud368}: GetFilteredSocket"]
            and len(deprecated) == 2 and all(stale in line for line in deprecated)
            and "Call0: calls GetTriPosition," in deprecated[0]
            and "GetTriPositionVelocityAndNormalBinormalTangentWS" in deprecated[1])


def test_port_call_function_specifiers():
    # 포트 함수 호출 노드에 UE FunctionSpecifiers(TMap<FName, FName>)를 원본 차례로 쓴다(09.16.9 PU8f5). 칸이
    # 없거나 빈 map이면 쓰지 않고, None 값은 빈 글이다. 쌍이 아니거나 이름이 아니거나 키가 없으면 ConvertError다.
    cls = "NiagaraDataInterfaceParticleRead"
    ref = array_di(cls)

    def call(specifiers):
        props = {"Signature": {"Name": "GetFloatByIndex"}, "FunctionScript": {},
                 "FunctionDisplayName": "Call"}
        if specifiers is not None:
            props["FunctionSpecifiers"] = specifiers
        return node("NiagaraNodeFunctionCall", "Call", [pin("Reader", "in", ref, links=[f"{INPUT}.Reader"]),
                                                       pin("Value", "out", INT)], props)

    def nodes(specifiers):
        return [curve_input(INPUT, "Di", ref, "Reader"), call(specifiers)]

    extra = [curve_di(INPUT, "Di", {}, cls)]

    def value(specifiers):
        return find(run(nodes(specifiers), extra), "Call")["properties"]["value"]

    absent = value(None)
    empty = value([])
    written = value([["Attribute", "Age"], ["Other", "None"]])
    return ("specifiers" not in absent and "specifiers" not in empty
            and written["specifiers"] == [{"key": "Attribute", "value": "Age"}, {"key": "Other", "value": ""}]
            and written["portType"] == "ParticleReadPort"
            and raises(nodes({"Attribute": "Age"}), "FunctionSpecifiers: not a map", extra)
            and raises(nodes([["Attribute"]]), "is not a key and value pair", extra)
            and raises(nodes([["Attribute", 1]]), "is not a pair of names", extra)
            and raises(nodes([["None", "Age"]]), "has no key", extra)
            and raises(nodes([["", "Age"]]), "has no key", extra))


def test_curl_noise_golden_header():
    # 시험 헤더의 비트가 모의(port_goldens.py)와 같다 — 헤더가 낡지 않게(clang-format 차이는 보지 않고 비트 차례만).
    import port_goldens
    literal = re.compile(r"0x[0-9A-F]{8}u")
    counts = re.compile(r"inline constexpr uint32 (\w+Count|Axes) = (\d+);")
    written = CURL_GOLDEN_HEADER.read_text(encoding="utf-8")
    model = port_goldens.curl_noise_header()
    return (literal.findall(written) == literal.findall(model) and len(literal.findall(model)) > 0
            and counts.findall(written) == counts.findall(model))


def test_debug_draw_golden_header():
    # DebugDraw golden 헤더(09.19.11 PU8g2)의 비트·경우 표가 모의와 같다(clang-format 차이는 보지 않는다).
    import port_goldens
    literal = re.compile(r"0x[0-9A-F]{8}u")
    rows = re.compile(r'\{"(\w+)", "(\w+)", ([\d, ]+)')
    written = DEBUG_DRAW_GOLDEN_HEADER.read_text(encoding="utf-8")
    model = port_goldens.debug_draw_header()
    return (literal.findall(written) == literal.findall(model) and len(literal.findall(model)) > 0
            and rows.findall(re.sub(r"\s+", " ", written)) == rows.findall(re.sub(r"\s+", " ", model)))


# ---- 엔진 원본 라이브러리(09.21.14 PU8g4f) ----

def exits(call):
    """True when call stops the generator (SystemExit)."""
    try:
        call()
    except SystemExit:
        return True
    return False


def ue_version(**fields):
    """A UE version data record with the defaults the reader yields."""
    data = {"Version": {"MajorVersion": 1, "MinorVersion": 0, "VersionGuid": "1" * 32,
                        "bIsVisibleInVersionSelector": True},
            "Source": {"ref": "X.NiagaraScriptSource_0"}, "ModuleUsageBitmask": 1,
            "LibraryVisibility": "ENiagaraScriptLibraryVisibility::Library",
            "NumericOutputTypeSelectionMode": "ENiagaraNumericOutputTypeSelectionMode::Largest",
            "ConversionScriptExecution": "ENiagaraPythonUpdateScriptReference::ScriptAsset",
            "UpdateScriptExecution": "ENiagaraPythonUpdateScriptReference::None", "LastGeneratedVMId": {"a": 1},
            "DeprecationMessage": {"text": ""}, "NoteMessage": {"text": ""}, "InlineGraphFormat": []}
    data.update(fields)
    return data


def test_library_version_choice():
    # 판 결정(PUD386): 판 관리가 꺼지면 VersionData[0](ExposedVersion이 없어도), 켜지면 노출 판, 노출 판이 없으면 오류.
    first, second = ue_version(), ue_version(Source={"ref": "X.NiagaraScriptSource_1"})
    second["Version"] = dict(second["Version"], VersionGuid="2" * 32)
    off = {"bVersioningEnabled": False, "ExposedVersion": "9" * 32, "VersionData": [first, second]}
    on = {"bVersioningEnabled": True, "ExposedVersion": "2" * 32, "VersionData": [first, second]}
    lost = {"bVersioningEnabled": True, "ExposedVersion": "9" * 32, "VersionData": [first, second]}
    return (generate_library.ue_converted_version(off, "P") is first
            and generate_library.ue_converted_version(on, "P") is second
            and exits(lambda: generate_library.ue_converted_version(lost, "P")))


def test_library_metadata():
    # UE 메타데이터 읽기(PUD391·PUD392): major·minor, 폐기 추천 id·이유는 폐기일 때만, 실험·안내 글, 추천 대상 id가
    # 없으면 오류.
    ids = {"Modules/Target": ("aaaaaaaa-0000-0000-0000-000000000001", ZERO_GUID)}
    script = {"path": "Modules/Old"}
    recommendation = {"ref": "/Niagara/Modules/Target.Target"}
    major = ue_version(Version={"MajorVersion": 2, "MinorVersion": 1, "VersionGuid": "1" * 32})
    deprecated = ue_version(bDeprecated=True, DeprecationRecommendation=recommendation,
                            DeprecationMessage={"text": "Use Target."}, NoteMessage={"text": "Place last."},
                            bExperimental=True, ExperimentalMessage={"text": "Early."})
    quiet = ue_version(DeprecationRecommendation=recommendation, DeprecationMessage={"text": "Unused."},
                       ExperimentalMessage={"text": "Unused."})
    missing = ue_version(bDeprecated=True, DeprecationRecommendation={"ref": "/Niagara/Modules/Gone.Gone"})
    first = generate_library.version_properties(script, {}, major, ids)
    second = generate_library.version_properties(script, {}, deprecated, ids)
    third = generate_library.version_properties(script, {}, quiet, ids)
    moved = ("deprecated", "deprecationRecommendation", "deprecationNote", "experimental", "experimentalNote",
             "usageNote")
    return (first["version.major"] == 2 and first["version.minor"] == 1
            and second["deprecated"] is True and second["deprecationRecommendation"] == ids["Modules/Target"][0]
            and second["deprecationNote"] == "Use Target." and second["usageNote"] == "Place last."
            and second["experimental"] is True and second["experimentalNote"] == "Early."
            and not any(key in third for key in moved)
            and exits(lambda: generate_library.version_properties(script, {}, missing, ids)))


def test_library_metadata_closed_list():
    # 닫힌 목록(PUD395): 모르는 키·옮기지 않는 키의 기본값 아닌 값·모르는 미룸 값은 오류, 미룸 키의 아는 값은 알림.
    def check(data, script_props=None, exports=()):
        notices = []
        generate_library.check_metadata("P", list(exports), script_props or {"VersionData": []}, data, notices)
        return notices

    rule = {"class": "NiagaraValidationRule_NoFixedDeltaTime", "name": "NiagaraValidationRule_NoFixedDeltaTime_0",
            "outer": "X", "props": {}}
    other_rule = dict(rule, **{"class": "NiagaraValidationRule_NoEvents"})
    rules = {"VersionData": [], "ValidationRules": [{"ref": "X.NiagaraValidationRule_NoFixedDeltaTime_0"}]}
    core = [{"Definitions": {"ref": "/Niagara/ParameterDefinitions/CoreParameters.CoreParameters"}}]
    timeline = [["NiagaraTimelineSectionClass", "MovieSceneNiagaraEmitterSection"], ["TimelineMode", "Key"]]
    return (check(ue_version()) == []
            and exits(lambda: check(ue_version(Unknown=1)))
            and exits(lambda: check(ue_version(DebugDrawMessage={"text": "x"})))
            and exits(lambda: check(ue_version(UpdateScriptExecution="ENiagaraPythonUpdateScriptReference::ScriptAsset")))
            and exits(lambda: check(ue_version(Version={"MajorVersion": 1, "Extra": 1})))
            and exits(lambda: check(ue_version(), {"VersionData": [], "Strange": 1}))
            and len(check(ue_version(ParameterDefinitionsSubscriptions=core))) == 1
            and exits(lambda: check(ue_version(ParameterDefinitionsSubscriptions=[
                {"Definitions": {"ref": "/Game/Defs.Defs"}}])))
            and len(check(ue_version(ScriptMetaData=timeline))) == 1
            and exits(lambda: check(ue_version(ScriptMetaData=[["Other", "Value"]])))
            and len(check(ue_version(), rules, [rule])) == 1
            and exits(lambda: check(ue_version(), rules, [other_rule]))
            and exits(lambda: check(ue_version(), rules, [dict(rule, props={"Severity": 1})])))


def test_library_names():
    # 이름(PUD396): SCRIPTS 이름은 id 표 줄 이름과 같고, 대소문자를 무시해 겹치면 오류다.
    def check(scripts, text):
        original = generate_library.SCRIPTS
        generate_library.SCRIPTS = scripts
        try:
            generate_library.check_names(text)
        finally:
            generate_library.SCRIPTS = original

    row = ('inline constexpr AssetId PlumeEngineScriptAlphaId{};\n'
           '    {PlumeEngineScriptAlphaId, PlumeEngineScriptAlphaVersionId, "/Engine/Plume/A/Alpha",\n')
    return (not exits(lambda: check([{"path": "A/Alpha", "name": "Alpha"}, {"path": "B/Beta", "name": "Beta"}], row))
            and exits(lambda: check([{"path": "A/Alpha", "name": "Other"}], row))
            and exits(lambda: check([{"path": "B/alpha", "name": "alpha"}], row))
            and exits(lambda: check([{"path": "B/X", "name": "Beta"}, {"path": "C/X", "name": "BETA"}], row))
            and not exits(lambda: check(generate_library.SCRIPTS,
                                        generate_library.IDS_HEADER.read_text(encoding="utf-8"))))


def versioned_engine(engine):
    """A temporary engine folder with the Test/Versioned callee (input X, output Y) and the real tables convert reads."""
    root = Path(engine) / "SourceArt" / "Plume" / "Test"
    root.mkdir(parents=True)
    callee = [callee_node("Plume.Input", {"usage": "Parameter", "name": "X", "type": "float"}),
              callee_node("Plume.Output", {"outputs": [{"name": "Y", "type": "float"}]})]
    (root / "Versioned.rplumescript").write_bytes(
        callee_source(str(uuid.uuid5(NAMESPACE, "versioned")), callee).encode("utf-8"))
    module_sources = [source for source, _ in ue2plume.ROCKS_MODULE_ENUM_TABLES.values()]
    for rel in {"Runtime/PlumeSchema/Private/PlumeOpTable.cpp", *ue2plume.ROCKS_ENUM_SOURCES, *module_sources}:
        target = Path(engine) / "Source" / rel
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes((ENGINE / "Source" / rel).read_bytes())


def versioned_call(selected, callee="Test/Versioned"):
    """A function call node to callee with SelectedScriptVersion selected (an input X, an output Y)."""
    return node("NiagaraNodeFunctionCall", "Call", [pin("X", "in", FLOAT, default="1.0"), pin("Y", "out", FLOAT)],
                {"FunctionScript": {"ref": f"/Niagara/{callee}.{callee.rsplit('/', 1)[-1]}"},
                 "FunctionDisplayName": "Call", "SelectedScriptVersion": selected})


def test_call_version_choice():
    # 호출 판 결정(PUD386 — UE FixupFunctionScriptVersion): 판 관리가 꺼진 피호출의 판 고름은 무시, 켜진 피호출의 빈 판은
    # 첫 판(노출 판과 다르면 옛 판 규칙을 찾고 없으면 오류), VersionData에 없는 판은 오류, 노출 판은 규칙 없이 통과.
    first, exposed = "A" * 32, "B" * 32
    path = "Test/Versioned"
    versioned = {path: ue_script_package([(exposed, "NiagaraScriptSource_1"), (first, "NiagaraScriptSource_0")])}
    first_first = {path: ue_script_package([(first, "NiagaraScriptSource_0"), (exposed, "NiagaraScriptSource_1")])}
    first_first[path][0]["props"]["ExposedVersion"] = exposed
    plain = {path: ue_script_package()}
    with tempfile.TemporaryDirectory() as engine:
        versioned_engine(engine)

        def attempt(selected, callees):
            try:
                graph = {"class": "NiagaraGraph", "name": "NiagaraGraph_0", "outer": SOURCE_OUTER,
                         "props": {"Nodes": [{"ref": f"{GRAPH_OUTER}.Call"}]}}
                convert({"engine": engine, "content": None, "ue_exports": [graph, versioned_call(selected)],
                         "source": SOURCE, "path": PATH, "role": "Function", "asset_id": ZERO_GUID,
                         "version_id": ZERO_GUID, "properties": {}, "header": [], "ue_callees": callees})
            except ConvertError as error:
                return str(error)
            return "ok"

        return (attempt("C" * 32, plain) == "ok"
                and attempt("", versioned) == "ok"
                and "is not exposed and has no rule" in attempt("", first_first)
                and "does not exist" in attempt("C" * 32, versioned)
                and attempt(exposed, versioned) == "ok")


def stale_call(pin_fields, direction="in"):
    """A call to SetBoolByTimer-like callee with an extra old pin Old (fields override the pin)."""
    old = pin("Old", direction, FLOAT, default="0.0", persistent=ue2plume.ZERO_PERSISTENT)
    old.update(pin_fields)
    return old


def test_stale_call_pins():
    # 옛 핀(PUD387 — UE ReallocatePins): 연결 없고 기본값이 자동 값이거나 무시 표지면 버리고, 연결·고친 값·Guid·orphan
    # 표지·타입 다름은 ConvertError다. 버림은 방향별이다(출력 Y와 같은 이름의 옛 입력 Y를 버려도 출력 Y는 남는다).
    # Guid 없는 같은 이름 핀은 타입이 달라도 UE가 짝짓는다(PinMatchPredicateGuid): 연결·고친 값이 없으면 새 타입·피호출
    # 기본값으로 다시 짝짓고, 있으면 ConvertError다. 새 핀이 숫자 일반 타입이면 옛 타입을 그대로 둔다.
    path = "Test/Versioned"
    with tempfile.TemporaryDirectory() as engine:
        versioned_engine(engine)

        def attempt(extra_pin, retype_x=None, x_fields=None, inputs=None):
            call = versioned_call("")
            if extra_pin:
                call["pins"].append(extra_pin)
            if retype_x:
                call["pins"][0]["type"] = {"category": "Type", "object": retype_x}
            call["pins"][0].update(x_fields or {})
            graph = {"class": "NiagaraGraph", "name": "NiagaraGraph_0", "outer": SOURCE_OUTER,
                     "props": {"Nodes": [{"ref": f"{GRAPH_OUTER}.Call"}]}}
            try:
                text, _, _ = convert({"engine": engine, "content": None, "ue_exports": [graph, call],
                                      "source": SOURCE, "path": PATH, "role": "Function", "asset_id": ZERO_GUID,
                                      "version_id": ZERO_GUID, "properties": {}, "header": [],
                                      "ue_callees": {path: ue_script_package()}})
            except ConvertError as error:
                return str(error)
            if inputs is not None:
                document = json.loads("".join(line for line in text.splitlines(True) if not line.startswith("//")))
                calls = [item for item in document["graph"]["graphs"][0]["nodes"] if item["type"] == "Plume.Call"]
                found = [(record["name"], record["type"]) for record in calls[0]["properties"]["value"]["inputs"]]
                values = calls[0].get("inputDefaults") or {}
                # 피호출 X는 기본값이 없어 새 핀 값은 float 0이다(옛 int 값 7은 버린다).
                zero = base64.b64encode(struct.pack("<f", 0.0)).decode()
                return found == inputs and values["X"]["value"]["value"] == zero and "ok"
            return "Old" not in text and ('"Y"' in text) and "ok"

        same = stale_call({"autoDefault": "0.0"})
        ignored = stale_call({"default": "5.0", "autoDefault": "0.0", "bits": 8})
        changed = stale_call({"default": "5.0", "autoDefault": "0.0"})
        guid = stale_call({"autoDefault": "0.0", "persistent": "1" * 32})
        orphan = stale_call({"autoDefault": "0.0", "bits": 32})
        linked_pin = stale_call({"autoDefault": "0.0", "links": [{"label": "Other.Out"}]})
        linked_output = stale_call({"default": "", "autoDefault": "", "links": [{"label": "Other.In"}]}, "out")
        output = stale_call({"default": "", "autoDefault": ""}, "out")
        shadow = stale_call({"name": "Y", "autoDefault": "0.0"})
        rezero = {"persistent": ue2plume.ZERO_PERSISTENT, "default": "7", "autoDefault": "7"}
        return (attempt(same) == "ok" and attempt(ignored) == "ok" and attempt(output) == "ok"
                and attempt(shadow) == "ok"
                and "orphan" in attempt(changed) and "orphan" in attempt(guid) and "orphan" in attempt(orphan)
                and "orphan" in attempt(linked_pin) and "output 'Old'" in attempt(linked_output)
                and "orphan" in attempt(same, retype_x=INT)
                and attempt(None, INT, rezero, [("X", "float")]) == "ok"
                and "reset the value" in attempt(None, INT, dict(rezero, default="3"))
                and "move the link" in attempt(None, INT, dict(rezero, links=[{"label": "Other.Out"}]))
                and "orphan" in attempt(None, INT, dict(rezero, bits=32))
                and attempt(None, NUMERIC, rezero, [("X", "float")]) == "ok")


def test_old_version_rules():
    # 옛 판 규칙(09.21.14 규칙 2·8 — 06.12.19 PUD110): FindPlaneNormal 1.0은 Plane Point가 Vector3f라 노출 판 타입
    # (position)으로 부르고 연결마다 성분 Convert를 넣는다. XYZRotationToQuaternion 1.0은 핀 그대로 노출 판을 부른다.
    exposed = "B" * 32
    plane_old, xyz_old = "AF29DEF34712E8BB960473AD5B65E372", "AD28D47F44AD2612D8E6F9A08C359A77"

    def versioned(old):
        return ue_script_package([(exposed, "NiagaraScriptSource_1"), (old, "NiagaraScriptSource_0")])

    point = node("NiagaraNodeInput", "Point", [pin("Point", "out", VEC3)],
                 {"Input": {"name": "Point", "type": type_ref(VEC3)}, "Usage": "ENiagaraInputNodeUsage::Parameter"})
    plane_pins = [pin(f"Plane Point {index}", "in", VEC3, links=["Point.Point"]) for index in (1, 2, 3)]
    plane_pins += [pin("PlaneNormal", "out", VEC3), pin("ValidPlane", "out", BOOL),
                   pin("UnnormalizedNormal", "out", VEC3), pin("TriangleCenter", "out", VEC3)]
    plane = node("NiagaraNodeFunctionCall", "Plane", plane_pins,
                 {"FunctionScript": {"ref": "/Niagara/Functions/V2/FindPlaneNormal.FindPlaneNormal"},
                  "FunctionDisplayName": "Plane", "SelectedScriptVersion": plane_old})
    xyz = node("NiagaraNodeFunctionCall", "Xyz",
               [pin(axis, "in", FLOAT, default="0.0") for axis in "XYZ"]
               + [pin("Quaternion", "out", "/Script/CoreUObject.Quat4f")],
               {"FunctionScript": {"ref": "/Niagara/Functions/Rotation/XYZRotationToQuaternion.XYZRotationToQuaternion"},
                "FunctionDisplayName": "Xyz", "SelectedScriptVersion": xyz_old})
    document = run([point, plane, xyz], role="Function",
                   ue_callees={"Functions/V2/FindPlaneNormal": versioned(plane_old),
                               "Functions/Rotation/XYZRotationToQuaternion": versioned(xyz_old)})
    converts = [item for item in document["graph"]["graphs"][0]["nodes"] if item["type"] == "Plume.Convert"]
    plane_inputs = {item["name"]: item["type"] for item in find(document, "Plane")["properties"]["value"]["inputs"]}
    plane_outputs = {item["name"]: item["type"] for item in find(document, "Plane")["properties"]["value"]["outputs"]}
    convert_types = {(item["properties"]["value"]["inputs"][0]["type"],
                      item["properties"]["value"]["outputs"][0]["type"]) for item in converts}
    into_plane = {target[1] for source, target in edges(document)
                  if target[0] == node_id("Plane") and source[0] in {item["id"] for item in converts}}
    xyz_value = find(document, "Xyz")["properties"]["value"]
    return (len(converts) == 3 and convert_types == {("vec3", "position")}
            and into_plane == {"Plane Point 1", "Plane Point 2", "Plane Point 3"}
            and set(plane_inputs.values()) == {"position"} and plane_outputs["TriangleCenter"] == "position"
            and [item["name"] for item in xyz_value["inputs"]] == ["X", "Y", "Z"]
            and [(item["name"], item["type"]) for item in xyz_value["outputs"]] == [("Quaternion", "quat")])


def test_engine_constant_case():
    # 엔진 상수 대소문자(PUD390): 숨은 자동 binding 입력은 표 철자로, 표에 없는 이름은 오류, 맵 핀의 대소문자 다름은 오류.
    def hidden(name):
        props = {"Input": {"name": name, "type": type_ref("/Script/Niagara.NiagaraBool")},
                 "Usage": "ENiagaraInputNodeUsage::Parameter",
                 "ExposureOptions": {"bExposed": False, "bCanAutoBind": True, "bHidden": True}}
        return node("NiagaraNodeInput", INPUT, [pin(name, "out", BOOL)], props)

    def map_get(name):
        return node("NiagaraNodeParameterMapGet", "Get", [pin("Source", "in", MAP, links=[f"{INPUT}.InputMap"]),
                                                          pin(name, "out", BOOL)])

    document = run([hidden("Emitter.Localspace")])
    names = [item["properties"]["value"]["name"] for item in document["graph"]["graphs"][0]["nodes"]
             if item["type"] == "Plume.Input"]
    return (names == ["Emitter.LocalSpace"]
            and raises([hidden("Emitter.NoSuchConstant")], "is not an engine constant")
            and raises([map_input(), map_get("Emitter.Localspace")], "only in case"))



def test_map_get_default_convert():
    # Map Get 기본값 핀의 vec3 ↔ position 연결도 성분 Convert를 넣는다(06.12.19 PUD110 — 9.22 PU8g5d 마른 실행:
    # CollisionQuery 모듈의 Line Trace Origin 기본값).
    point = node("NiagaraNodeInput", "Point", [pin("Point", "out", VEC3)],
                 {"Input": {"name": "Point", "type": type_ref(VEC3)}, "Usage": "ENiagaraInputNodeUsage::Parameter"})
    get = node("NiagaraNodeParameterMapGet", "Get", [
        pin("Source", "in", MAP, links=[f"{INPUT}.InputMap"]),
        pin("None", "in", POSITION, links=["Point.Point"], persistent="OriginDefault"),
        pin("Module.Origin", "out", POSITION, persistent="Origin")],
        {"PinOutputToPinDefaultPersistentId": [["Origin", "OriginDefault"]]})
    document = run([map_input(), point, get])
    converts = [item for item in document["graph"]["graphs"][0]["nodes"] if item["type"] == "Plume.Convert"]
    convert_ids = {item["id"] for item in converts}
    value = converts[0]["properties"]["value"] if converts else {}
    return (len(converts) == 1
            and (value["inputs"][0]["type"], value["outputs"][0]["type"]) == ("vec3", "position")
            and ((node_id("Point"), "Output"), (converts[0]["id"], "Input")) in edges(document)
            and ((converts[0]["id"], "Output"), (node_id("Get"), "Module.Origin Default")) in edges(document)
            and not any(target == (node_id("Get"), "Module.Origin Default") and source[0] not in convert_ids
                        for source, target in edges(document)))


def test_inline_nested_calls():
    # 펼친 옛 판 안의 호출(9.23.5 PU8h3 — ScaleAttributesByCameraDistance가 NormalizeDistanceRange 1.0을 부르고 1.0이
    # DirectionAndLengthSafe 옛 판을 부른다): 안쪽 호출은 그대로 옮기고 그 옛 판 규칙도 적용한다. 바깥 호출과 이름이
    # 겹치면 UE GetUniqueName 꼴 새 이름이다. 펼친 판의 vec3 입력에 position을 이으면 성분 Convert를 넣는다.
    exposed, old = "DAA0A5A44CF95D110E12E8A82839D259", "12512CE44F87DA1B105BF6A023F01206"
    safe_exposed, safe_old = "C" * 32, "25933E6F43129927B4A40B91DF6E2B1E"

    def parameter(name, ref):
        return node("NiagaraNodeInput", f"In {name}", [pin("Input", "out", ref)],
                    {"Input": {"name": name, "type": type_ref(ref)}, "Usage": "ENiagaraInputNodeUsage::Parameter"})

    # 1.0 판 그래프: Subtract(Start, End) → DirectionAndLengthSafe 옛 판(V·Fallback) → Min(Length, Distance).
    inner = [parameter("Start Position", VEC3), parameter("End Position", VEC3), parameter("Distance", FLOAT),
             parameter("Fallback Vector", VEC3),
             node("NiagaraNodeOp", "Sub", [pin("A", "in", VEC3, links=["In Start Position.Input"]),
                                           pin("B", "in", VEC3, links=["In End Position.Input"]),
                                           pin("Result", "out", VEC3)], {"OpName": "Numeric::Subtract"}),
             node("NiagaraNodeFunctionCall", "Safe", [
                 pin("V", "in", VEC3, links=["Sub.Result"]),
                 pin("Fallback", "in", VEC3, links=["In Fallback Vector.Input"]),
                 pin("Direction", "out", VEC3), pin("Length", "out", FLOAT), pin("Below Threshold", "out", BOOL)],
                 {"FunctionScript": {"ref": "/Niagara/Functions/DirectionAndLengthSafe.DirectionAndLengthSafe"},
                  "FunctionDisplayName": "DirectionAndLengthSafe", "SelectedScriptVersion": safe_old}),
             node("NiagaraNodeOp", "Min", [pin("A", "in", FLOAT, links=["Safe.Length"]),
                                           pin("B", "in", FLOAT, links=["In Distance.Input"]),
                                           pin("Result", "out", FLOAT)], {"OpName": "Numeric::Min"}),
             node("NiagaraNodeOutput", "Out", [pin("Normalized Range", "in", FLOAT, links=["Min.Result"]),
                                               pin("Normalized Vector Between Positions", "in", VEC3,
                                                   links=["Safe.Direction"])],
                  {"Outputs": [{"name": "Normalized Range", "type": type_ref(FLOAT)},
                               {"name": "Normalized Vector Between Positions", "type": type_ref(VEC3)}]})]
    graph = {"class": "NiagaraGraph", "name": "NiagaraGraph_0", "outer": SOURCE_OUTER,
             "props": {"Nodes": [{"ref": f"{GRAPH_OUTER}.{item['name']}"} for item in inner]}}
    normalize = ue_script_package([(exposed, "NiagaraScriptSource_1"), (old, "NiagaraScriptSource_0")]) + [graph] + inner
    safe = ue_script_package([(safe_exposed, "NiagaraScriptSource_1"), (safe_old, "NiagaraScriptSource_0")])

    # 바깥 그래프: position 둘·거리 → NormalizeDistanceRange 1.0, 같은 이름의 DirectionAndLengthSafe 노출 판 호출.
    outer = [parameter("Camera", POSITION), parameter("Particle", POSITION), parameter("Range", FLOAT),
             node("NiagaraNodeFunctionCall", "Normalize", [
                 pin("Start Position", "in", VEC3, links=["In Camera.Input"]),
                 pin("End Position", "in", VEC3, links=["In Particle.Input"]),
                 pin("Distance", "in", FLOAT, links=["In Range.Input"]),
                 pin("Fallback Vector", "in", VEC3, default="0,0,1"),
                 pin("Normalized Range", "out", FLOAT), pin("Normalized Vector Between Positions", "out", VEC3)],
                 {"FunctionScript": {"ref": "/Niagara/Functions/NormalizeDistanceRange.NormalizeDistanceRange"},
                  "FunctionDisplayName": "NormalizeDistanceRange", "SelectedScriptVersion": old}),
             node("NiagaraNodeFunctionCall", "Direct", [
                 pin("Vector", "in", VEC3, default="1,0,0"), pin("Fallback Vector", "in", VEC3, default="0,0,1"),
                 pin("Threshold", "in", FLOAT, default="0.0001"),
                 pin("Direction", "out", VEC3), pin("Length", "out", FLOAT), pin("Below Threshold", "out", BOOL)],
                 {"FunctionScript": {"ref": "/Niagara/Functions/DirectionAndLengthSafe.DirectionAndLengthSafe"},
                  "FunctionDisplayName": "DirectionAndLengthSafe", "SelectedScriptVersion": safe_exposed}),
             node("NiagaraNodeOutput", "Result", [pin("Range", "in", FLOAT, links=["Normalize.Normalized Range"])],
                  {"Outputs": [{"name": "Range", "type": type_ref(FLOAT)}]})]
    callees = {"Functions/NormalizeDistanceRange": normalize, "Functions/DirectionAndLengthSafe": safe}
    document = run(outer, role="Function", ue_callees=callees)
    nodes = document["graph"]["graphs"][0]["nodes"]
    calls = {item["properties"]["value"]["name"]: item for item in nodes if item["type"] == "Plume.Call"}
    nested = calls.get("DirectionAndLengthSafe001")
    nested_inputs = [item["name"] for item in nested["properties"]["value"]["inputs"]] if nested else []
    converts = [item for item in nodes if item["type"] == "Plume.Convert"]
    convert_ids = {item["id"] for item in converts}
    subtract = next((item for item in nodes if item["type"] == "Plume.Op"
                     and item["properties"]["value"].get("op") == "Numeric::Subtract"), None)
    into_subtract = sorted(target[1] for source, target in edges(document)
                           if subtract and target[0] == subtract["id"] and source[0] in convert_ids)
    checks = [set(calls) == {"DirectionAndLengthSafe", "DirectionAndLengthSafe001"},
              # 안쪽 호출은 옛 판 규칙(V → Vector, Fallback → Fallback Vector)대로 노출 판을 부른다.
              nested_inputs == ["Vector", "Fallback Vector"],
              len(converts) == 2,
              {(item["properties"]["value"]["inputs"][0]["type"], item["properties"]["value"]["outputs"][0]["type"])
               for item in converts} == {("position", "vec3")},
              into_subtract == ["A", "B"],
              not any(item["id"] == node_id("Normalize") for item in nodes)]
    # 바깥에 같은 이름이 없으면 안쪽 호출은 원래 이름 그대로다.
    alone = run([item for item in outer if item["name"] != "Direct"], role="Function", ue_callees=callees)
    alone_calls = [item["properties"]["value"]["name"] for item in alone["graph"]["graphs"][0]["nodes"]
                   if item["type"] == "Plume.Call"]
    checks.append(alone_calls == ["DirectionAndLengthSafe"])
    # 펼친 판 안의 포트 함수 호출은 ConvertError다(포트 호출은 펼친 자리의 결합을 정할 수 없다).
    port_inner = [item for item in inner if item["name"] != "Safe"] + [
        parameter("Water", UNMAPPED_DI),
        node("NiagaraNodeFunctionCall", "Safe", [
            pin("Water", "in", UNMAPPED_DI, links=["In Water.Input"]), pin("V", "in", VEC3, links=["Sub.Result"]),
            pin("Direction", "out", VEC3), pin("Length", "out", FLOAT)],
            {"Signature": {"Name": "SampleWater"}, "FunctionScript": {}, "FunctionDisplayName": "Safe"})]
    port_graph = dict(graph, props={"Nodes": [{"ref": f"{GRAPH_OUTER}.{item['name']}"} for item in port_inner]})
    port_normalize = (ue_script_package([(exposed, "NiagaraScriptSource_1"), (old, "NiagaraScriptSource_0")])
                      + [port_graph] + port_inner)
    checks.append(raises(outer, "calls a port function", role="Function",
                         ue_callees={**callees, "Functions/NormalizeDistanceRange": port_normalize}))
    # 이름을 바꿔야 하는 안쪽 호출 이름이 이 그래프 맵 이름의 마디면 ConvertError다(이름을 바꾸면 맵 이름이 가리키는
    # 호출이 달라진다).
    mapped = outer[:-1] + [
        map_input(),
        node("NiagaraNodeParameterMapSet", "Set", [
            pin("Source", "in", MAP, links=[f"{INPUT}.InputMap"]),
            pin("Local.DirectionAndLengthSafe.Value", "in", FLOAT, links=["Normalize.Normalized Range"]),
            pin("Dest", "out", MAP)]),
        node("NiagaraNodeOutput", "Out", [pin("ParameterMap", "in", MAP, links=["Set.Dest"])],
             {"Outputs": [], "ScriptType": "ENiagaraScriptUsage::Module"})]
    checks.append(raises(mapped, "is not unique and a map name uses it", ue_callees=callees))
    return all(checks) and len(checks) == 9


def test_sim_target_enum():
    # UE ENiagaraSimTarget(9.23.5 PU8h3 — Emitter.SimulationTarget static switch): C++ enum이라 NATIVE_ENUMS 이름이고
    # Rocks PlumeSimTarget 항목과 값이 같다.
    rocks = load_rocks_enums(ENGINE)["PlumeSimTarget"]
    enums = Enums(None, ENGINE)
    sim_target = "/Script/Niagara.ENiagaraSimTarget"
    return (ue2plume.rocks_type(sim_target) == "PlumeSimTarget"
            and rocks == {0: "CPUSim", 1: "GPUComputeSim"}
            and [enums.value(sim_target, name) for name in ("CPUSim", "GPUComputeSim")] == [0, 1])

CHANNEL_READ_DI_CLASS = "NiagaraDataInterfaceDataChannelRead"
CHANNEL_WRITE_DI_CLASS = "NiagaraDataInterfaceDataChannelWrite"
CHANNEL_READ_DI = f"/Script/Niagara.{CHANNEL_READ_DI_CLASS}"
CHANNEL_WRITE_DI = f"/Script/Niagara.{CHANNEL_WRITE_DI_CLASS}"
EMITTER_ID = "/Script/Niagara.NiagaraEmitterID"
SPAWN_MODE = "/Script/Niagara.ENDIDataChannelSpawnMode"
SPAWN_SCALE_MODE = "/Script/Niagara.ENDIDataChannelSpawnScaleMode"
CONDITIONAL_OPERATOR = "/Script/Niagara.ENiagaraConditionalOperator"
VECTOR = "/Script/CoreUObject.Vector"
# UE 판 경계(NDCSpawnGroupOverrideDisabledByDefault — PUD603)와 그 앞 판이다.
NDC_GROUP_VERSION = 86
NDC_OLD_VERSION = 85
# 읽기·쓰기 DI의 생략된 태그 기본값(12.15.13 — RH:81–136·WH:109–165)이다.
CHANNEL_READ_DEFAULTS = {"autoLinkToSpawningChannel": True, "readCurrentFrame": False,
                         "updateSourceDataEveryTick": True, "overrideSpawnGroupToChannelIndex": False,
                         "onlySpawnOnceOnSubticks": True}
CHANNEL_WRITE_DEFAULTS = {"allocationMode": "Static", "allocationCount": 0, "publishToGame": False,
                          "publishToCpu": False, "publishToGpu": False, "updateDestinationDataEveryTick": True,
                          "onlyWriteOnceOnSubticks": True}


def channel_graph(props, cls, niagara_version=NDC_GROUP_VERSION, nodes=None):
    """채널 DI Input 노드(와 nodes)의 변환 결과(12.15.13 PU11c1c). niagara_version None은 판을 모르는 경우다."""
    ref = f"/Script/Niagara.{cls}"
    nodes = [curve_input(INPUT, "Di", ref, "Channel"), *(nodes or [])]
    graph = {"class": "NiagaraGraph", "name": "NiagaraGraph_0", "outer": SOURCE_OUTER,
             "props": {"Nodes": [{"ref": f"{GRAPH_OUTER}.{item['name']}"} for item in nodes]}}
    spec = {"engine": ENGINE, "content": None, "ue_exports": [graph, *nodes, curve_di(INPUT, "Di", props, cls)],
            "source": SOURCE, "path": PATH, "role": "Module", "asset_id": ZERO_GUID, "version_id": ZERO_GUID,
            "properties": {}, "header": [], "warnings": []}
    if niagara_version is not None:
        spec["niagara_version"] = niagara_version
    text, _, _ = convert(spec)
    return json.loads("".join(line for line in text.splitlines(True) if not line.startswith("//")))


def channel_properties(props, cls, niagara_version=NDC_GROUP_VERSION):
    entry = channel_graph(props, cls, niagara_version)["version"]["portDefaults"][0]
    return entry["properties"] if entry["class"] == ue2plume.DATA_PORTS[cls] else None


def channel_fails(props, text, cls, niagara_version=NDC_GROUP_VERSION, nodes=None):
    try:
        channel_graph(props, cls, niagara_version, nodes)
    except ConvertError as error:
        return text in str(error)
    return False


def test_channel_read_port_mapping():
    # 읽기 DI(12.15.13 PU11c1c): bool 칸 다섯(기본값·값), 옛 판이면 생략된 spawn group 칸이 참(PUD603 — 판 85 참,
    # 86 거짓, 판을 모르면 ConvertError, 태그가 있으면 판을 보지 않음), CompiledData·MergeId는 버리고 Channel 경로·
    # AccessContext·모르는 칸·bool 아닌 값은 ConvertError다.
    cls = CHANNEL_READ_DI_CLASS
    flipped = {field: not value for field, value in CHANNEL_READ_DEFAULTS.items()}
    tags = {"bAutoLinkToSpawningNDC": False, "bReadCurrentFrame": True, "bUpdateSourceDataEveryTick": False,
            "bOverrideSpawnGroupToDataChannelIndex": True, "bOnlySpawnOnceOnSubticks": False}
    old = dict(CHANNEL_READ_DEFAULTS, overrideSpawnGroupToChannelIndex=True)
    checks = [
        ue2plume.DATA_PORTS[cls] == "ChannelReadPort", cls not in ue2plume.BLOCKED_PORTS,
        channel_properties({}, cls) == CHANNEL_READ_DEFAULTS,
        channel_properties({}, cls, NDC_GROUP_VERSION + 1) == CHANNEL_READ_DEFAULTS,
        channel_properties({}, cls, NDC_OLD_VERSION) == old,
        channel_properties({}, cls, 0) == old,
        channel_properties(tags, cls) == flipped,
        channel_properties({"bOverrideSpawnGroupToDataChannelIndex": False}, cls, NDC_OLD_VERSION)
        == CHANNEL_READ_DEFAULTS,
        channel_properties({"bOverrideSpawnGroupToDataChannelIndex": False}, cls, None) == CHANNEL_READ_DEFAULTS,
        channel_properties({"CompiledData": {"_struct": "NDIDataChannelCompiledData"}, "MergeId": "x",
                            "Channel": {"ref": ""}}, cls) == CHANNEL_READ_DEFAULTS,
        channel_fails({}, "the default depends on the package Niagara version", cls, None),
        channel_fails({}, "Niagara version True is not an int", cls, True),
        channel_fails({"Channel": {"ref": "/Game/NDC.NDC"}}, "data channel references cannot be carried", cls),
        channel_fails({"Channel": "/Game/NDC.NDC"}, "data channel references cannot be carried", cls),
        channel_fails({"AccessContext": {}}, "access context cannot be carried", cls),
        channel_fails({"Other": 1}, "unknown NiagaraDataInterfaceDataChannelRead fields ['Other']", cls),
    ]
    checks.extend(channel_fails({tag: 1}, f"{tag}: 1 is not a bool", cls) for tag in tags)
    return all(checks) and len(checks) == 16 + len(tags)


def test_channel_write_port_mapping():
    # 쓰기 DI(12.15.13 PU11c1c): 모드(Static·Dynamic)·할당 수(uint32)·bool 칸 다섯의 기본값과 값, CompiledData·
    # MergeId는 버리고 Channel 경로·AccessContext·모르는 모드·uint32 아닌 수·bool 아닌 값·모르는 칸은 ConvertError다.
    cls = CHANNEL_WRITE_DI_CLASS
    tags = {"bPublishToGame": True, "bPublishToCPU": True, "bPublishToGPU": True,
            "bUpdateDestinationDataEveryTick": False, "bOnlyWriteOnceOnSubticks": False}
    written = {"allocationMode": "Dynamic", "allocationCount": 4294967295, "publishToGame": True,
               "publishToCpu": True, "publishToGpu": True, "updateDestinationDataEveryTick": False,
               "onlyWriteOnceOnSubticks": False}
    checks = [
        ue2plume.DATA_PORTS[cls] == "ChannelWritePort", cls not in ue2plume.BLOCKED_PORTS,
        channel_properties({}, cls) == CHANNEL_WRITE_DEFAULTS,
        # 쓰기 DI는 판을 보지 않는다(UE Serialize 옛 기본값이 없다).
        channel_properties({}, cls, None) == CHANNEL_WRITE_DEFAULTS,
        channel_properties({"AllocationMode": "ENiagaraDataChannelAllocationMode::Dynamic",
                            "AllocationCount": 4294967295, **tags}, cls) == written,
        channel_properties({"AllocationMode": "ENiagaraDataChannelAllocationMode::Static", "AllocationCount": 16},
                           cls) == dict(CHANNEL_WRITE_DEFAULTS, allocationCount=16),
        channel_properties({"CompiledData": {}, "MergeId": "x", "Channel": None}, cls) == CHANNEL_WRITE_DEFAULTS,
        channel_fails({"AllocationMode": "ENiagaraDataChannelAllocationMode::Other"}, "has no Rocks value", cls),
        channel_fails({"AllocationCount": -1}, "AllocationCount: -1 is not a uint32", cls),
        channel_fails({"AllocationCount": 4294967296}, "is not a uint32", cls),
        channel_fails({"AllocationCount": True}, "is not a uint32", cls),
        channel_fails({"AllocationCount": 1.0}, "is not a uint32", cls),
        channel_fails({"Channel": {"ref": "/Game/NDC.NDC"}}, "data channel references cannot be carried", cls),
        channel_fails({"AccessContext": {}}, "access context cannot be carried", cls),
        channel_fails({"Other": 1}, "unknown NiagaraDataInterfaceDataChannelWrite fields ['Other']", cls),
    ]
    checks.extend(channel_fails({tag: 0}, f"{tag}: 0 is not a bool", cls) for tag in tags)
    return all(checks) and len(checks) == 15 + len(tags)


def channel_call(function, version, cls=CHANNEL_READ_DI_CLASS, pins=(), specifiers=None):
    """채널 포트 호출 노드: 멤버 핀 `DataChannel interface`(UE 철자 — PUD602)와 pins."""
    member = pin("DataChannel interface", "in", f"/Script/Niagara.{cls}", links=[f"{INPUT}.Channel"])
    items = [member, *pins]
    for item in items:
        item["persistent"] = ue2plume.ZERO_PERSISTENT
    signature = {"Name": function}
    if version:
        signature["FunctionVersion"] = version
    props = {"Signature": signature, "FunctionScript": {}, "FunctionDisplayName": "Call"}
    if specifiers is not None:
        props["FunctionSpecifiers"] = specifiers
    return node("NiagaraNodeFunctionCall", "Call", items, props)


def channel_call_value(call_node, cls=CHANNEL_READ_DI_CLASS):
    return find(channel_graph({}, cls, nodes=[call_node]), "Call")


def test_channel_port_calls():
    # 채널 호출(12.15.13 PU11c1c): 함수 열의 이름·판·멤버 핀(PUD602)을 그대로 옮기고 생성 함수 핀 타입(Emitter ID·
    # 모드·연산자)은 Plume 타입이다. 가변 핀은 다른 핀처럼 옮긴다. 판 0 SpawnConditional·틀린 판·모르는 함수는
    # ConvertError다.
    read_calls = {function: channel_call_value(channel_call(function, version))["properties"]["value"]
                  for function, version in ue2plume.CHANNEL_READ_FUNCTIONS.items()}
    write_calls = {function: channel_call_value(channel_call(function, version, CHANNEL_WRITE_DI_CLASS),
                                                CHANNEL_WRITE_DI_CLASS)["properties"]["value"]
                   for function, version in ue2plume.CHANNEL_WRITE_FUNCTIONS.items()}
    spawn = channel_call("SpawnConditional", 1, pins=[
        pin("Enable", "in", BOOL), pin("Emitter ID", "in", EMITTER_ID), pin("Mode", "in", SPAWN_MODE,
                                                                             default="Accumulate"),
        pin("Operator", "in", CONDITIONAL_OPERATOR, default="GreaterThanOrEqual"),
        pin("Min Spawn Count", "in", INT), pin("Max Spawn Count", "in", INT), pin("Height", "in", FLOAT)])
    spawn_node = channel_call_value(spawn)
    inputs = {item["name"]: item["type"] for item in spawn_node["properties"]["value"]["inputs"]}
    scale = channel_call_value(channel_call("ScaleSpawnCount", 0, pins=[pin("Mode", "in", SPAWN_SCALE_MODE,
                                                                            default="Scale")]))
    write = channel_call_value(channel_call("Write", 0, CHANNEL_WRITE_DI_CLASS, pins=[
        pin("Emit", "in", BOOL), pin("Index", "in", INT), pin("Position", "in", VECTOR),
        pin("Success", "out", BOOL)]), CHANNEL_WRITE_DI_CLASS)["properties"]["value"]
    write_pins = [(item["name"], item["type"]) for item in write["inputs"] + write["outputs"]]
    defaults = spawn_node["inputDefaults"]
    checks = [
        all(value["function"] == function and value["portType"] == "ChannelReadPort"
            and value.get("functionVersion", 0) == ue2plume.CHANNEL_READ_FUNCTIONS[function]
            and (value["inputs"][0]["name"], value["inputs"][0]["type"]) == ("DataChannel interface", "ChannelReadPort")
            for function, value in read_calls.items()),
        all(value["function"] == function and value["portType"] == "ChannelWritePort"
            and "functionVersion" not in value
            and (value["inputs"][0]["name"], value["inputs"][0]["type"]) == ("DataChannel interface", "ChannelWritePort")
            for function, value in write_calls.items()),
        len(read_calls) == 7 and len(write_calls) == 3,
        read_calls["SpawnConditional"]["functionVersion"] == 1,
        inputs["Emitter ID"] == "PlumeEmitterId", inputs["Mode"] == "PlumeChannelSpawnMode",
        inputs["Operator"] == "PlumeConditionalOperator", inputs["Height"] == "float",
        inputs["Min Spawn Count"] == "int",
        base64.b64decode(defaults["Mode"]["value"]["value"]) == struct.pack("<i", 1),
        base64.b64decode(defaults["Operator"]["value"]["value"]) == struct.pack("<i", 5),
        # 빈 Emitter ID 핀은 UE 기본값 ID −1이다(첫 이미터가 아니다). 빈 bool·int 핀은 값을 두지 않는다(타입 0).
        base64.b64decode(defaults["Emitter ID"]["value"]["value"]) == struct.pack("<i", -1),
        set(defaults) == {"Mode", "Operator", "Emitter ID"},
        base64.b64decode(scale["inputDefaults"]["Mode"]["value"]["value"]) == struct.pack("<i", 1),
        {item["name"]: item["type"] for item in scale["properties"]["value"]["inputs"]}["Mode"]
        == "PlumeChannelSpawnScaleMode",
        write_pins == [("DataChannel interface", "ChannelWritePort"), ("Emit", "bool"), ("Index", "int"),
                       ("Position", "vec3"), ("Success", "bool")],
        channel_fails({}, "SpawnConditional version 0 has no Emitter ID pin", CHANNEL_READ_DI_CLASS,
                      nodes=[channel_call("SpawnConditional", 0)]),
        channel_fails({}, "DataChannelRead function SpawnConditional version 2 is not 1", CHANNEL_READ_DI_CLASS,
                      nodes=[channel_call("SpawnConditional", 2)]),
        channel_fails({}, "DataChannelRead function Num version 1 is not 0", CHANNEL_READ_DI_CLASS,
                      nodes=[channel_call("Num", 1)]),
        channel_fails({}, "unknown DataChannelRead function Write", CHANNEL_READ_DI_CLASS,
                      nodes=[channel_call("Write", 0)]),
        channel_fails({}, "unknown DataChannelWrite function Consume", CHANNEL_WRITE_DI_CLASS,
                      nodes=[channel_call("Consume", 0, CHANNEL_WRITE_DI_CLASS)]),
        channel_fails({}, "DataChannelWrite function Append version 1 is not 0", CHANNEL_WRITE_DI_CLASS,
                      nodes=[channel_call("Append", 1, CHANNEL_WRITE_DI_CLASS)]),
    ]
    return all(checks) and len(checks) == 22


def test_channel_var_type():
    # specifier VarType(12.15.13): UE 타입 정의 글의 ClassStructOrEnum(따옴표·class 접두 꼴 모두)을 Plume 타입
    # 이름으로 바꾼다. 호출 노드의 VarType만 바뀌고 VarName은 그대로다. 다른 꼴·/Script 밖·대응 없는 타입은
    # ConvertError다.
    mapping = ue2plume.CHANNEL_VAR_TYPES
    plain = {name: ue2plume.channel_var_type(f'(ClassStructOrEnum="/Script/Niagara.{name}",UnderlyingType=0)', "w")
             for name in mapping}
    wrapped = ue2plume.channel_var_type(
        "(ClassStructOrEnum=/Script/CoreUObject.ScriptStruct'/Script/CoreUObject.Vector',UnderlyingType=0,Flags=0)",
        "w")
    bare = ue2plume.channel_var_type("(ClassStructOrEnum=/Script/Niagara.NiagaraPosition)", "w")

    def fails(value, text):
        try:
            ue2plume.channel_var_type(value, "w")
        except ConvertError as error:
            return text in str(error)
        return False

    direct = channel_call("SpawnDirect", 0, specifiers=[
        ["VarName", "Count"], ["VarType", '(ClassStructOrEnum="/Script/Niagara.NiagaraInt32",UnderlyingType=0)']])
    specifiers = channel_call_value(direct)["properties"]["value"]["specifiers"]
    checks = [
        plain == mapping, wrapped == "vec3", bare == "position",
        specifiers == [{"key": "VarName", "value": "Count"}, {"key": "VarType", "value": "int"}],
        fails("NiagaraInt32", "is not a Niagara type definition"),
        fails('(UnderlyingType=0,ClassStructOrEnum="/Script/Niagara.NiagaraInt32")', "is not a Niagara type"),
        fails("(ClassStructOrEnum=/Script/CoreUObject.ScriptStruct'/Script/Niagara.NiagaraInt32)",
              "is not a Niagara type definition"),
        fails('(ClassStructOrEnum="/Game/Types.NiagaraInt32")', "is not a data channel variable type"),
        fails('(ClassStructOrEnum="/Script/Niagara.NiagaraMatrix")', "is not a data channel variable type"),
        channel_fails({}, "is not a data channel variable type", CHANNEL_READ_DI_CLASS, nodes=[channel_call(
            "ScaleSpawnCount", 0, specifiers=[["VarType", '(ClassStructOrEnum="/Script/Niagara.NiagaraID")']])]),
    ]
    return all(checks) and len(checks) == 10


def test_channel_spawn_enums():
    # 생성 함수 enum 셋(12.15.13): UE C++ enum 항목(숨은 Max 뺌)은 EnginePlume 테이블과 이름·값이 같고, 기본값 Max는
    # "unknown enum default"다.
    enums = Enums(None, ENGINE)
    rocks = load_rocks_enums(ENGINE)
    pairs = [(SPAWN_MODE, "PlumeChannelSpawnMode", ["Override", "Accumulate", "None"]),
             (SPAWN_SCALE_MODE, "PlumeChannelSpawnScaleMode", ["Override", "Scale"]),
             (CONDITIONAL_OPERATOR, "PlumeConditionalOperator",
              ["Equals", "NotEqual", "LessThan", "LessThanOrEqual", "GreaterThan", "GreaterThanOrEqual"])]
    checks = []
    for ref, rocks_name, names in pairs:
        checks.append(ue2plume.rocks_type(ref) == rocks_name)
        checks.append(rocks[rocks_name] == dict(enumerate(names)))
        checks.append([enums.value(ref, name) for name in names] == list(range(len(names))))
        try:
            enums.value(ref, "Max")
            checks.append(False)
        except ConvertError as error:
            checks.append("unknown enum default 'Max'" in str(error))
    checks.append(ue2plume.rocks_type(EMITTER_ID) == "PlumeEmitterId")
    return all(checks) and len(checks) == 4 * len(pairs) + 1


def test_reader_custom_versions():
    # 패키지 Niagara 판(PUD603): summary GUID는 UE FGuid 넷(A·B·C·D uint32)의 16진 글이고, UeScripts는 읽은 패키지의
    # 판을 인라인 피호출 변환에 넘긴다. 판 태그가 없는 패키지와 시험이 넣은 패키지는 판을 모른다(None).
    data = struct.pack("<IIII", 0xFCF57AFA, 0x50764283, 0xB9A9E658, 0xFFA02D32)
    guid = uasset_reader.Reader(data, ["None"], 0, len(data)).guid()
    versions_by_path = {"Old": {ue2plume.NIAGARA_CUSTOM_VERSION_GUID: NDC_OLD_VERSION}, "Bare": {}}
    original = uasset_reader.read_exports

    def fake_read_exports(path, custom_versions=None):
        custom_versions.update(versions_by_path[Path(path).stem])
        return []

    uasset_reader.read_exports = fake_read_exports
    try:
        scripts = ue2plume.UeScripts("Content", {"Preloaded": []})
        old, bare, preloaded = (scripts.niagara_version(name) for name in ("Old", "Bare", "Preloaded"))
    finally:
        uasset_reader.read_exports = original
    return (guid == ue2plume.NIAGARA_CUSTOM_VERSION_GUID and old == NDC_OLD_VERSION and bare is None
            and preloaded is None and ue2plume.NIAGARA_NDC_SPAWN_GROUP_OVERRIDE_DISABLED == NDC_GROUP_VERSION)


TESTS = [test_library_version_choice, test_library_metadata, test_library_metadata_closed_list, test_library_names,
         test_call_version_choice, test_stale_call_pins, test_old_version_rules, test_map_get_default_convert, test_engine_constant_case,
         test_skeletal_mesh_port_mapping, test_skeletal_mesh_library_enums, test_skeletal_mesh_tables_match_engine,
         test_skeletal_mesh_call_notes, test_static_mesh_port_mapping, test_id_defaults, test_static_mesh_library_enums,
         test_static_mesh_tables_match_engine, test_static_mesh_call_notes,
         test_camera_port_mapping, test_split_screen_enum, test_debug_draw_port_mapping, test_debug_draw_specifiers, test_export_port_mapping, test_port_call_map_pins, test_output_tag, test_output_tag_map_pins, test_op_static, test_select_selector, test_empty_binding,
         test_op_enum_numeric_input, test_static_switch_exposed_selector, test_text_dev_notes, test_int_default,
         test_usage_selector_struct, test_mesh_tri_coordinate_struct, test_enum_value_redirect, test_function_output_pins, test_duplicate_call_names,
         test_nested_module_alias, test_rich_curve_key_read, test_curve_omitted_defaults, test_curve_written_fields,
         test_curve_value_rules, test_curve_class_mapping, test_blocked_ports, test_curve_port_call_types,
         test_curve_same_name_inputs, test_curve_rejected_subobjects, test_ue_luts_header, test_ue_luts_full_list, test_data_port_mapping,
         test_renderer_info_port_mapping, test_renderer_info_enums,
         test_array_port_mapping, test_matrix_native_read, test_port_call_function_version,
         test_particle_read_port_mapping, test_port_call_function_specifiers,
         test_curl_noise_golden_header, test_debug_draw_golden_header,
         test_collision_query_port_mapping, test_collision_channel_enum, test_collision_query_old_versions, test_inline_nested_calls, test_sim_target_enum,
         test_mouse_position_port_mapping, test_channel_read_port_mapping, test_channel_write_port_mapping,
         test_channel_port_calls, test_channel_var_type, test_channel_spawn_enums, test_reader_custom_versions]


def main():
    failed = 0
    for test in TESTS:
        try:
            passed = test()
        except Exception as error:  # noqa: BLE001 — 시험 하나의 예외는 그 시험 실패다.
            print(f"FAIL {test.__name__}: {type(error).__name__}: {error}")
            failed += 1
            continue
        print(("PASS " if passed else "FAIL ") + test.__name__)
        failed += 0 if passed else 1
    print(f"{len(TESTS) - failed}/{len(TESTS)} passed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
