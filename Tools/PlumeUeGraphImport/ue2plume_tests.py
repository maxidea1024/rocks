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
through nested calls (06.12.24 PU4f5c — PUD128). Exit code 1 when a check fails.
"""

import base64
import json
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


def run(nodes, extra=(), role="Module"):
    graph = {"class": "NiagaraGraph", "name": "NiagaraGraph_0", "outer": SOURCE_OUTER,
             "props": {"Nodes": [{"ref": f"{GRAPH_OUTER}.{item['name']}"} for item in nodes]}}
    text, _, _ = convert({"engine": ENGINE, "content": None, "ue_exports": [graph, *nodes, *extra], "source": SOURCE,
                          "path": PATH, "role": role, "asset_id": ZERO_GUID, "version_id": ZERO_GUID,
                          "properties": {}, "header": []})
    return json.loads("".join(line for line in text.splitlines(True) if not line.startswith("//")))


def node_id(name):
    return str(uuid.uuid5(NAMESPACE, f"{PATH}/{name}"))


def find(document, name):
    return next(item for item in document["graph"]["graphs"][0]["nodes"] if item["id"] == node_id(name))


def edges(document):
    return [(tuple(edge["from"]), tuple(edge["to"])) for edge in document["graph"]["graphs"][0]["edges"]]


def raises(nodes, text, extra=(), role="Module"):
    try:
        run(nodes, extra, role)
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
    # "Source", 변수는 "OutputMap", 06.12.24 PUD128). 모듈 출력 맵 핀은 Source다. 핀·변수 수가 다르면 ConvertError다.
    function = run([map_input(), function_output(["Source"], ["OutputMap"])], role="Function")
    module_output = node("NiagaraNodeOutput", "Out", [pin("ParameterMap", "in", MAP, links=[f"{INPUT}.InputMap"])],
                         {"Outputs": [], "ScriptType": "ENiagaraScriptUsage::Module"})
    module = run([map_input(), module_output])
    output = find(function, "Out")["properties"]["value"]["outputs"]
    return (edges(function) == [((node_id(INPUT), "Output"), (node_id("Out"), "OutputMap"))]
            and [item["name"] for item in output] == ["OutputMap"]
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
            and raises(port_duplicate(), "port call name")
            # UE IsNumeric: 부호·소수점 하나도 숫자다("-12" 접미를 떼면 X).
            and call_names(run(call_chain(["X-12", "X-12"]))) == ["X-12", "X"]
            # UE는 FName 숫자 접미(_1)를 떼고 비교한다 — 바꿔야 하면 ConvertError, 겹치지 않으면 그대로.
            and raises(call_chain(["Change_1", "change_1"]), "UE name number suffix")
            and call_names(run(call_chain(["Change_1", "Change_01"]))) == ["Change_1", "Change_01"])


def port_duplicate():
    """call_chain with the second call a port call (no FunctionScript)."""
    nodes = call_chain(["Change", "Change"])
    nodes[2]["props"]["FunctionScript"] = {}
    return nodes


def callee_source(asset, nodes):
    body = {"version": {"id": ZERO_GUID}, "graph": {"graphs": [{"nodes": nodes}]}}
    return f"// Test callee.\n// Asset id {asset}.\n{json.dumps(body)}\n"


def callee_node(kind, value):
    return {"type": kind, "properties": {"value": value}}


def nested_module_alias(inner_name, self_call=False):
    """Callees.find of Outer, which calls Inner (MapGet inner_name) and, with self_call, itself."""
    outer_asset, inner_asset = str(uuid.uuid5(NAMESPACE, "outer")), str(uuid.uuid5(NAMESPACE, "inner"))
    with tempfile.TemporaryDirectory() as engine:
        root = Path(engine) / "SourceArt" / "Plume" / "Test"
        root.mkdir(parents=True)
        calls = [callee_node("Plume.Call", {"script": inner_asset})]
        if self_call:
            calls.insert(0, callee_node("Plume.Call", {"script": outer_asset}))
        (root / "Outer.rplumescript").write_bytes(callee_source(outer_asset, calls).encode("utf-8"))
        inner = [callee_node("Plume.MapGet", {"inputs": [], "outputs": [{"name": inner_name}]})]
        (root / "Inner.rplumescript").write_bytes(callee_source(inner_asset, inner).encode("utf-8"))
        return Callees(engine).find("/Niagara/Test/Outer.Outer")["moduleAlias"]


def test_nested_module_alias():
    # UE 별칭은 호출 스택 전체를 잇는다(BuildCurrentAliases — Outer.Call.Inner.X): 피호출 안 호출이 Module 별칭을
    # 쓰면 피호출도 쓰는 것으로 본다(자기 호출은 한 번만 따라간다 — 06.12.24 PUD128).
    return (nested_module_alias("Module.X") and not nested_module_alias("Local.X")
            and not nested_module_alias("Local.X", self_call=True))


TESTS = [test_output_tag, test_output_tag_map_pins, test_op_static, test_select_selector, test_empty_binding,
         test_op_enum_numeric_input, test_static_switch_exposed_selector, test_text_dev_notes, test_int_default,
         test_usage_selector_struct, test_enum_value_redirect, test_function_output_pins, test_duplicate_call_names,
         test_nested_module_alias]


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
