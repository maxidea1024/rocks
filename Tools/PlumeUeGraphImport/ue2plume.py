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
"""
import base64
import json
import re
import struct
import uuid
from pathlib import Path

ZERO_GUID = "00000000-0000-0000-0000-000000000000"
NAMESPACE = uuid.UUID("7d0c6f1e-4b8a-4c52-9a51-3f3a2c1e5b70")

UE_TYPES = {
    "NiagaraFloat": "float", "NiagaraInt32": "int", "NiagaraBool": "bool", "Vector3f": "vec3",
    "Vector": "vec3", "Vector2f": "vec2", "Vector2D": "vec2", "Vector4f": "vec4", "Vector4": "vec4",
    "LinearColor": "color", "Quat4f": "quat", "Quat": "quat", "NiagaraPosition": "position",
    "NiagaraNumeric": "genericNumeric", "NiagaraMatrix": "matrix", "NiagaraParameterMap": "parameterMap",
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
}
FLOAT_WIDTH = {"float": 1, "vec2": 2, "vec3": 3, "vec4": 4, "color": 4, "quat": 4, "position": 3, "matrix": 16}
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
    raise ConvertError(f"unknown UE type {ref!r}")


def pin_type(pin):
    obj = pin["type"].get("object") or ""
    if obj:
        return rocks_type(obj)
    raise ConvertError(f"pin {pin['name']!r} has no type object")


def zero_bytes(type_name):
    if type_name in FLOAT_WIDTH:
        return b"\0" * (4 * FLOAT_WIDTH[type_name])
    return b"\0" * 4


def parse_default(text, type_name):
    """UE pin default text → value bytes (None for an empty text)."""
    if text == "":
        return None
    if type_name == "bool":
        if text.lower() not in ("true", "false"):
            raise ConvertError(f"bool default {text!r}")
        return struct.pack("<i", -1 if text.lower() == "true" else 0)
    if type_name == "int":
        return struct.pack("<i", int(text))
    if type_name.startswith("Plume"):
        match = re.fullmatch(r"NewEnumerator(\d+)", text)
        if not match:
            raise ConvertError(f"enum default {text!r}")
        return struct.pack("<i", int(match.group(1)))
    if type_name in FLOAT_WIDTH or type_name == "genericNumeric":
        values = [float(part) for part in text.split(",")]
        width = 1 if type_name == "genericNumeric" else FLOAT_WIDTH[type_name]
        if len(values) != width:
            raise ConvertError(f"default {text!r} for {type_name}")
        return struct.pack(f"<{width}f", *values)
    raise ConvertError(f"default {text!r} for {type_name}")


def pin_record(name, type_name, is_static=False):
    return {"name": name, "type": type_name, "isStatic": is_static}


class Callees:
    """Rocks sources by UE path: asset id, version id, static input names."""

    def __init__(self, engine):
        self.root = Path(engine) / "SourceArt" / "Plume"

    def find(self, ue_ref):
        path = ref_name_path(ue_ref)
        source = self.root / (path + ".rplumescript")
        if not source.exists():
            raise ConvertError(f"callee source missing: {source}")
        text = source.read_text(encoding="utf-8")
        match = re.search(r"Asset id ([0-9a-f-]{36})", text)
        if not match:
            raise ConvertError(f"callee has no asset id line: {source}")
        body = json.loads("".join(line for line in text.splitlines(True) if not line.startswith("//")))
        statics = set()
        required = {}
        for graph in body["graph"]["graphs"]:
            for node in graph["nodes"]:
                if node["type"] == "Plume.Input":
                    value = node["properties"]["value"]
                    if value.get("isStatic"):
                        statics.add(value["name"])
                    else:
                        required[value["name"]] = value.get("defaultValue", "") == ""
        return {"asset": match.group(1), "version": body["version"]["id"], "statics": statics,
                "noDefault": required}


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
        ops[name.group(1)] = (pins.get("inputs", []), pins.get("outputs", []))
    return ops


def load_engine_constants(engine):
    """Engine constant names (Engine.*, Emitter.*) from PlumeEngineConstants.cpp."""
    text = (Path(engine) / "Source" / "Runtime" / "Plume" / "Private" / "PlumeEngineConstants.cpp").read_text(
        encoding="utf-8")
    table = re.search(r"EngineConstantTable\[\] = \{(.*?)\n\};", text, re.S)
    if not table:
        raise ConvertError("PlumeEngineConstants.cpp has no EngineConstantTable")
    return set(re.findall(r'\{"([^"]+)", ', table.group(1)))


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
    prefix = spec["path"] + "/"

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
    for name in order:
        export = by_name[name]
        if export["class"] != "NiagaraNodeOp":
            continue
        op_name = export["props"]["OpName"]
        if op_name not in op_pins:
            raise ConvertError(f"{name}: op {op_name} is not in the Rocks op table")
        for direction, rocks_pins in (("in", op_pins[op_name][0]), ("out", op_pins[op_name][1])):
            rocks_names = [pin[0] for pin in rocks_pins]
            ue_pins = [pin for pin in export.get("pins") or []
                       if pin and pin["direction"] == direction and pin["type"]["category"] != "Misc"
                       and pin["name"] != "Add"]
            if len(ue_pins) != len(rocks_names):
                raise ConvertError(f"{name}: {op_name} has {len(ue_pins)} {direction} pins, Rocks {len(rocks_names)}")
            for pin, (rocks_name, rocks_type_name) in zip(ue_pins, rocks_pins):
                alias[(name, direction, pin["name"])] = rocks_name
                generic[(name, direction, rocks_name)] = rocks_type_name == "GenericNumeric"

    def pin_name(node, direction, name):
        return alias.get((node, direction, name), name)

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

    def wire_inputs(name, export, skip=()):
        for pin in real_pins(export, "in"):
            if pin["name"] in skip:
                continue
            for link in pin["links"]:
                if link:
                    from_node, from_pin = source_of(link["label"])
                    edges.append({"from": [node_id(from_node), from_pin],
                                  "to": [node_id(name), pin_name(name, "in", pin["name"])]})

    def literal_defaults(export, typed=True):
        node = export["name"]
        defaults = {}
        pin_types = []
        for pin in real_pins(export, "in"):
            if any(pin["links"]):
                continue
            type_name = pin_type(pin)
            if type_name == "genericNumeric":
                type_name = "float"
            raw = parse_default(pin["default"], type_name)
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
            if type_name == "genericNumeric":
                data = b""
            if not exposed and auto_bind and usage == "Parameter":
                # 숨은 자동 binding 매개변수 Input은 엔진 상수 읽기다(6.12.15절 SimulationPosition 전례).
                # 다른 용도(TranslatorConstant·Attribute·SystemConstant)는 UE 값을 그대로 둔다.
                if value["name"] not in engine_constants:
                    raise ConvertError(f"{name}: hidden auto-bind input {value['name']!r} is not an engine constant")
                usage, auto_bind, hidden, data = "SystemConstant", False, False, b""
            add(name, "Plume.Input", "PlumeInputNodeProperties", {
                "exposed": exposed, "canAutoBind": auto_bind, "hidden": hidden, "name": value["name"],
                "type": type_name, "defaultValue": b64(data),
                "callSortPriority": first_sort[value["name"]], "isStatic": False,
                "usage": INPUT_USAGE[usage], "required": bool(exposure.get("bRequired", True))}, export)
        elif cls == "NiagaraNodeOutput":
            outputs = [pin_record(var["name"], rocks_type(var["type"]["ClassStructOrEnum"]["ref"]))
                       for var in props.get("Outputs", [])]
            usage = props.get("ScriptType", "")
            add(name, "Plume.Output", "PlumeOutputNodeProperties",
                {"outputs": outputs if spec["role"] == "Function" else [], "role": spec["role"], "stageId": ZERO_GUID},
                export)
            wire_inputs(name, export)
        elif cls == "NiagaraNodeOp":
            defaults, pin_types = literal_defaults(export)
            value = {"addedInputs": [], "op": props["OpName"]}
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
        elif cls == "NiagaraNodeIf":
            defaults, _ = literal_defaults(export, typed=False)
            add(name, "Plume.If", "PlumePinListProperties", {"outputs": var_outputs(props)}, export, defaults or None)
            wire_inputs(name, export)
        elif cls == "NiagaraNodeSelect":
            selector = rocks_type(props["SelectorPinType"]["ClassStructOrEnum"]["ref"])
            defaults, _ = literal_defaults(export, typed=False)
            add(name, "Plume.Select", "PlumeSelectNodeProperties", {
                "selectorType": selector, "caseCount": int(props.get("NumOptionsPerVariable", 2)),
                "outputs": var_outputs(props)}, export, defaults or None)
            wire_inputs(name, export)
        elif cls == "NiagaraNodeStaticSwitch":
            data = props.get("SwitchTypeData") or {}
            switch_type = data.get("SwitchType", "ENiagaraStaticSwitchType::Bool").split("::")[-1]
            enum_type = rocks_type(data["Enum"]["ref"]) if switch_type == "Enum" else ""
            if switch_type == "Enum":
                raise ConvertError(f"{name}: enum static switch case names need the UE display name map")
            defaults, _ = literal_defaults(export, typed=False)
            add(name, "Plume.StaticSwitch", "PlumeStaticSwitchNodeProperties", {
                "switchType": {"Bool": "Bool", "Integer": "Integer", "Enum": "Enum"}[switch_type],
                "enumType": enum_type, "caseCount": int(props.get("NumOptionsPerVariable", 2)),
                "inputParameter": props["InputParameterName"], "exposeAsPin": bool(data.get("bExposeAsPin", False)),
                "switchConstant": data.get("SwitchConstant", "") or "", "outputs": var_outputs(props)},
                export, defaults or None)
            wire_inputs(name, export)
        elif cls == "NiagaraNodeFunctionCall":
            callee = callees.find(props["FunctionScript"]["ref"])
            ins = real_pins(export, "in")
            outs = real_pins(export, "out")
            propagated = [item["SwitchParameter"]["name"] for item in props.get("PropagatedStaticSwitchParameters", [])]
            for item in props.get("PropagatedStaticSwitchParameters", []):
                if item.get("PropagatedName"):
                    raise ConvertError(f"{name}: renamed propagation {item['PropagatedName']!r}")
            defaults = {}
            for pin in ins:
                if any(pin["links"]) or pin["name"] in propagated:
                    continue
                type_name = pin_type(pin)
                raw = parse_default(pin["default"], type_name)
                if raw is None and callee["noDefault"].get(pin["name"]):
                    # UE 핀의 빈 기본값 문자열은 0 값이다(피호출 기본값이 없는 필수 입력).
                    raw = zero_bytes(type_name)
                if raw is not None:
                    defaults[pin["name"]] = raw
            add(name, "Plume.Call", "PlumeCallNodeProperties", {
                "name": props["FunctionDisplayName"], "script": callee["asset"], "scriptVersion": callee["version"],
                "function": "", "portType": "", "debugState": "NoDebug",
                "inputs": [pin_record(pin["name"], pin_type(pin), pin["name"] in callee["statics"]) for pin in ins],
                "outputs": [pin_record(pin["name"], pin_type(pin)) for pin in outs]}, export, defaults or None)
            wire_inputs(name, export, skip=propagated)
            for parameter in propagated:
                if parameter not in statics:
                    raise ConvertError(f"{name}: propagated {parameter!r} is not a static of this script")
                edges.append({"from": [node_id("Static/" + parameter), "Output"], "to": [node_id(name), parameter]})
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

    graph_id = str(uuid.uuid5(NAMESPACE, prefix + "graph"))
    document = {
        "format": "rocks.plume-script-source", "formatVersion": 1, "properties": {"role": spec["role"]},
        "version": {"id": spec["version_id"], "properties": spec["properties"]},
        "graph": {"format": "rocks.graph-document", "formatVersion": 1, "domain": "Plume", "documentFormatVersion": 1,
                  "mainGraph": graph_id,
                  "graphs": [{"id": graph_id, "role": "Main", "nodes": nodes, "edges": edges, "comments": [],
                              "bookmarks": []}]},
    }
    header = "".join(f"// {line}\n" for line in spec["header"])
    header += f"// Asset id {spec['asset_id']}.\n"
    return header + json.dumps(document, indent=2, ensure_ascii=False) + "\n", len(nodes), len(edges)
