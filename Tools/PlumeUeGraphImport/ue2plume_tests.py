"""Converter tests for ue2plume (Docs/Design/Plume 06.12.20 PU4f3a — PUD117).

Usage: python -I ue2plume_tests.py

Builds small UE graphs as uasset_reader export lists (no UE package needed) and checks the converted source:
static pins (MapGet output through a reroute, Op all-static and partly static), the Select selector type
(stored, unreadable stored → Selector pin, mismatch), Binding variables without a binding name, and
NiagaraNodeOutputTag (properties, input pins in order without AddPin, map pins Source·Dest, literal
defaults, unknown severity), and Op generic numeric pins fed by an enum (PU4f3c — PUD119: a linked pin stays generic
numeric even through a reroute, only the enum literal pin is typed), and the reader's Base text history DevNotes
string (06.12.21 PU4f4a — FortniteMainBranch version 260), and the UE int default parse, UsageSelector and the
SpawnInfo struct zero default (06.12.23 PU4f5b). Exit code 1 when a check fails.
"""

import base64
import json
import struct
import sys
import uuid
from pathlib import Path

HERE = Path(__file__).resolve().parent
ENGINE = HERE.parents[1] / "Engine"
sys.path.insert(0, str(HERE))
from ue2plume import NAMESPACE, ZERO_GUID, ConvertError, convert, parse_int_default  # noqa: E402

FLOAT = "/Script/Niagara.NiagaraFloat"
SPAWN_INFO = "/Script/Niagara.NiagaraSpawnInfo"
BOOL = "/Script/Niagara.NiagaraBool"
INT = "/Script/Niagara.NiagaraInt32"
MAP = "/Script/Niagara.NiagaraParameterMap"
NUMERIC = "/Script/Niagara.NiagaraNumeric"
STATE = "/Script/Niagara.ENiagaraExecutionState"
SOURCE = "NiagaraScriptSource_0"
SOURCE_OUTER = "Pkg." + SOURCE
GRAPH_OUTER = SOURCE_OUTER + ".NiagaraGraph_0"
PATH = "Test/Graph"
INPUT = "NiagaraNodeInput_0"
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


def run(nodes, extra=()):
    graph = {"class": "NiagaraGraph", "name": "NiagaraGraph_0", "outer": SOURCE_OUTER,
             "props": {"Nodes": [{"ref": f"{GRAPH_OUTER}.{item['name']}"} for item in nodes]}}
    text, _, _ = convert({"engine": ENGINE, "content": None, "ue_exports": [graph, *nodes, *extra], "source": SOURCE,
                          "path": PATH, "role": "Module", "asset_id": ZERO_GUID, "version_id": ZERO_GUID,
                          "properties": {}, "header": []})
    return json.loads("".join(line for line in text.splitlines(True) if not line.startswith("//")))


def node_id(name):
    return str(uuid.uuid5(NAMESPACE, f"{PATH}/{name}"))


def find(document, name):
    return next(item for item in document["graph"]["graphs"][0]["nodes"] if item["id"] == node_id(name))


def edges(document):
    return [(tuple(edge["from"]), tuple(edge["to"])) for edge in document["graph"]["graphs"][0]["edges"]]


def raises(nodes, text, extra=()):
    try:
        run(nodes, extra)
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


def usage_selector(info_default=""):
    props = {"OutputVars": [{"name": "Info", "type": type_ref(SPAWN_INFO)}]}
    pins = [pin("Info if Particle", "in", SPAWN_INFO, "Struct", default=info_default),
            pin("Info if Emitter", "in", SPAWN_INFO, "Struct"), pin("Info if System", "in", SPAWN_INFO, "Struct"),
            pin("Info", "out", SPAWN_INFO, "Struct")]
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


TESTS = [test_output_tag, test_output_tag_map_pins, test_op_static, test_select_selector, test_empty_binding,
         test_op_enum_numeric_input, test_static_switch_exposed_selector, test_text_dev_notes, test_int_default,
         test_usage_selector_struct]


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
