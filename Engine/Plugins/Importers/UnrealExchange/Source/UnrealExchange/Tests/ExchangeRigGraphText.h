#pragma once

#include "ExchangeControlRigTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>

// 교환 Control Rig의 그래프를 짧은 글로 적는다(Docs/Design/UnrealExchange 28.14절).
namespace rocks::exchange_test {

// 시험에 쓰는 구조와 열거형이다. Mode의 값은 차례와 다르고 띄엄띄엄하다. EulerTransform의 칸은
// UE가 적는 차례다.
inline constexpr StringView RigGraphTypes = R"([
  {"path": "/Script/Test.Item", "kind": "Struct", "fields": [
    {"name": "Weight", "type": "double", "typeObject": "", "isArray": false},
    {"name": "Count", "type": "int32", "typeObject": "", "isArray": false}]},
  {"path": "/Script/Test.Mode", "kind": "Enum", "values": [
    {"name": "Low", "value": 0}, {"name": "High", "value": 5}, {"name": "Far", "value": 100}]},
  {"path": "/Script/Test.Small", "kind": "Enum", "values": [
    {"name": "Two", "value": 2}, {"name": "One", "value": 1}]},
  {"path": "/Script/Test.Other", "kind": "Enum", "values": [
    {"name": "Two", "value": 4}, {"name": "Second", "value": 2}]},
  {"path": "/Script/Test.Pair", "kind": "Struct", "fields": [
    {"name": "X", "type": "double", "typeObject": "", "isArray": false},
    {"name": "Y", "type": "double", "typeObject": "", "isArray": false}]},
  {"path": "/Script/Test.Bag", "kind": "Struct", "fields": [
    {"name": "Size", "type": "double", "typeObject": "", "isArray": false},
    {"name": "Values", "type": "double", "typeObject": "", "isArray": true}]},
  {"path": "/Script/AnimationCore.EulerTransform", "kind": "Struct", "fields": [
    {"name": "Location", "type": "FVector", "typeObject": "/Script/CoreUObject.Vector",
     "isArray": false},
    {"name": "Rotation", "type": "FRotator", "typeObject": "/Script/CoreUObject.Rotator",
     "isArray": false},
    {"name": "Scale", "type": "FVector", "typeObject": "/Script/CoreUObject.Vector",
     "isArray": false}]}])";

// 덤프의 그래프를 짧은 글로 적는다.
//
// 핀은 "방향 이름 타입 [값]"을 ';'로 나눈다. 방향은 In, Out, IO, Const이고, 타입 exec은 실행 핀,
// 뒤에 []를 붙이면 배열이다. 값은 공백이 없는 JSON이다. 방향 Var는 함수가 읽는 바깥 변수의 핀이고
// 값 자리에 묶은 변수의 경로를 적는다. 시작 노드에서는 OutVar다:
//   text.Node("Pick", "Dispatch", "/Script/RigVM.RigVMDispatch_If",
//             "In Condition bool true; In True double 1; In False double 2; Out Result double");
//
// 실행 노드는 Step이 앞의 것에 이어 붙인다. 갈래를 옮길 때는 From을 부른다. Log는 double 배열 변수
// log에 값을 더하는 노드를 잇는다.
struct RigGraphText {
    explicit RigGraphText(Allocator& allocator) noexcept
        : allocator(allocator), nodes(allocator), links(allocator), variables(allocator),
          graphs(allocator), locals(allocator), line(allocator) {
        Variable("log", "double[]", "[]");
    }

    // 다른 rig를 적으려고 처음으로 되돌린다.
    void Reset() noexcept {
        for (StringBuilder<>* const each : {&nodes, &links, &variables, &graphs, &locals, &line}) {
            each->Clear();
        }

        nodeCount = 0;
        logCount = 0;
        Variable("log", "double[]", "[]");
    }

    static StringView ObjectOf(StringView type) noexcept {
        const struct {
            StringView type;
            StringView object;
        } known[] = {
            {"FVector", "/Script/CoreUObject.Vector"},
            {"FTransform", "/Script/CoreUObject.Transform"},
            {"FRigElementKey", "/Script/ControlRig.RigElementKey"},
            {"FItem", "/Script/Test.Item"},
            {"EMode", "/Script/Test.Mode"},
            {"ESmall", "/Script/Test.Small"},
            {"EOther", "/Script/Test.Other"},
            {"FPair", "/Script/Test.Pair"},
            {"FBag", "/Script/Test.Bag"},
            {"FRotator", "/Script/CoreUObject.Rotator"},
            {"FEulerTransform", "/Script/AnimationCore.EulerTransform"},
            {"UObject", "/Script/CoreUObject.Object"},
            {"ERigMetaDataNameSpace", "/Script/ControlRig.ERigMetaDataNameSpace"},
            {"ETraceTypeQuery", "/Script/Engine.ETraceTypeQuery"},
            {"ERigVMClampSpatialMode", "/Script/RigVM.ERigVMClampSpatialMode"},
        };
        for (const auto& item : known) {
            if (item.type == type) {
                return item.object;
            }
        }

        return StringView();
    }

    void AppendType(StringBuilderBase& out, StringView type) noexcept {
        const bool isArray = type.EndsWith("[]");
        const StringView element = isArray ? type.SliceBytes(0, type.ByteCount() - 2) : type;
        CHECK(out.TryAppendFormat(R"("type": "{}", "typeObject": "{}", "isArray": {})", element,
                                  ObjectOf(element),
                                  isArray ? StringView("true") : StringView("false")));
    }

    void Variable(StringView name, StringView type, StringView value) noexcept {
        AppendVariable(variables, name, type, value);
    }

    // 다음에 끝낼 함수의 지역 변수다.
    void Local(StringView name, StringView type, StringView value) noexcept {
        AppendVariable(locals, name, type, value);
    }

    void AppendVariable(StringBuilderBase& out, StringView name, StringView type,
                        StringView value) noexcept {
        CHECK(out.TryAppendFormat(R"({}{{"name": "{}", "isPublic": true, "value": {}, )",
                                  out.View().IsEmpty() ? StringView() : StringView(","), name,
                                  value));
        AppendType(out, type);
        CHECK(out.TryAppend("}"));
    }

    void AppendPin(StringBuilderBase& out, StringView text, bool isFirst) noexcept {
        StringView parts[4];
        StringView rest = text;
        for (StringView& part : parts) {
            while (rest.StartsWith(" ")) {
                rest = rest.SliceBytes(1, rest.ByteCount() - 1);
            }

            StringView after;
            part = rest;
            if (rest.Split(" ", part, after)) {
                rest = after;
            } else {
                part = rest;
                rest = StringView();
            }
        }

        const bool isOuter = parts[0] == "Var" || parts[0] == "OutVar";
        const StringView direction =
            parts[0] == "In" || parts[0] == "Var"
                ? StringView("Input")
                : (parts[0] == "Out" || isOuter
                       ? StringView("Output")
                       : (parts[0] == "IO" ? StringView("IO") : StringView("Visible")));
        CHECK(out.TryAppendFormat(R"({}{{"name": "{}", "direction": "{}", )",
                                  isFirst ? StringView() : StringView(", "), parts[1], direction));
        if (parts[2].StartsWith("exec")) {
            CHECK(out.TryAppendFormat(
                R"("isExecute": true, "type": "FRigVMExecutePin", "isArray": {}}})",
                parts[2] == "exec[]" ? StringView("true") : StringView("false")));
            return;
        }

        AppendType(out, parts[2]);
        if (isOuter) {
            CHECK(out.TryAppendFormat(R"(, "isInputVariable": true, "boundVariable": "{}")",
                                      parts[3]));
        } else if (!parts[3].IsEmpty()) {
            CHECK(out.TryAppendFormat(R"(, "value": {})", parts[3]));
        }

        CHECK(out.TryAppend("}"));
    }

    void AppendPins(StringBuilderBase& out, StringView pins) noexcept {
        StringView rest = pins;
        bool isFirst = true;
        while (!rest.IsEmpty()) {
            StringView pin = rest;
            StringView after;
            if (!rest.Split(";", pin, after)) {
                pin = rest;
                after = StringView();
            }

            AppendPin(out, pin, isFirst);
            isFirst = false;
            rest = after;
        }
    }

    void Node(StringView name, StringView kind, StringView type, StringView pins,
              StringView extra = {}) noexcept {
        CHECK(nodes.TryAppendFormat(
            R"({}{{"name": "{}", "kind": "{}", "type": "{}", "position": [{}, 0], {}"pins": [)",
            nodes.View().IsEmpty() ? StringView() : StringView(",\n"), name, kind, type,
            nodeCount * 200, extra));
        ++nodeCount;
        AppendPins(nodes, pins);
        CHECK(nodes.TryAppend("]}"));
    }

    void Dispatch(StringView name, StringView type, StringView pins) noexcept {
        StringBuilder<> path(allocator);
        CHECK(path.TryAppendFormat("/Script/RigVM.RigVMDispatch_{}", type));
        Node(name, "Dispatch", path.View(), pins);
    }

    void Link(StringView from, StringView to) noexcept {
        CHECK(links.TryAppendFormat(R"({}["{}", "{}"])",
                                    links.View().IsEmpty() ? StringView() : StringView(", "), from,
                                    to));
    }

    // 다음 실행 노드는 핀 place에 이어진다. 예: "Loop.Completed"
    void From(StringView place) noexcept {
        line.Clear();
        CHECK(line.TryAppend(place));
    }

    // 만든 노드 name을 실행 줄에 잇고 그 뒤로 옮긴다.
    void Join(StringView name, StringView pin = "ExecuteContext") noexcept {
        StringBuilder<> place(allocator);
        CHECK(place.TryAppendFormat("{}.{}", name, pin));
        Link(line.View(), place.View());
        From(place.View());
    }

    void Event(StringView name = "Begin",
               StringView type = "/Script/ControlRig.RigUnit_BeginExecution") noexcept {
        Node(name, "Unit", type, "Out ExecuteContext exec");
        StringBuilder<> place(allocator);
        CHECK(place.TryAppendFormat("{}.ExecuteContext", name));
        From(place.View());
    }

    void UserEvent(StringView name, StringView eventName) noexcept {
        StringBuilder<> pins(allocator);
        CHECK(
            pins.TryAppendFormat(R"(Out ExecuteContext exec; In EventName FName "{}")", eventName));
        Node(name, "Unit", "/Script/RigVM.RigVMFunction_UserDefinedEvent", pins.View());
        StringBuilder<> place(allocator);
        CHECK(place.TryAppendFormat("{}.ExecuteContext", name));
        From(place.View());
    }

    // 변수를 읽는 노드다. 출력은 Value다.
    void Get(StringView name, StringView variable, StringView type,
             StringView scope = "Rig") noexcept {
        StringBuilder<> extra(allocator);
        StringBuilder<> pins(allocator);
        CHECK(extra.TryAppendFormat(R"("variable": "{}", "isGetter": true, "scope": "{}", )",
                                    variable, scope));
        CHECK(pins.TryAppendFormat("Out Value {}", type));
        Node(name, "Variable", "", pins.View(), extra.View());
    }

    // 변수를 쓰는 노드를 줄에 잇는다. 입력은 Value다.
    void Set(StringView name, StringView variable, StringView type, StringView value = {},
             StringView scope = "Rig") noexcept {
        StringBuilder<> extra(allocator);
        StringBuilder<> pins(allocator);
        CHECK(extra.TryAppendFormat(R"("variable": "{}", "isGetter": false, "scope": "{}", )",
                                    variable, scope));
        CHECK(pins.TryAppendFormat("IO ExecutePin exec; In Value {} {}", type, value));
        Node(name, "Variable", "", pins.View(), extra.View());
        Join(name, "ExecutePin");
    }

    // log에 값을 더하는 노드를 줄에 잇는다. from이 비면 value를 적는다.
    void Log(StringView from, StringView value = "0") noexcept {
        StringBuilder<> name(allocator);
        StringBuilder<> getter(allocator);
        StringBuilder<> pins(allocator);
        StringBuilder<> place(allocator);
        CHECK(name.TryAppendFormat("Log{}", logCount));
        CHECK(getter.TryAppendFormat("GetLog{}", logCount));
        ++logCount;
        CHECK(
            pins.TryAppendFormat("IO ExecuteContext exec; IO Array double[] []; In Element double "
                                 "{}; Out Index int32",
                                 value));
        Get(getter.View(), "log", "double[]");
        Dispatch(name.View(), "ArrayAdd", pins.View());
        CHECK(place.TryAppendFormat("{}.Value", getter.View()));
        StringBuilder<> array(allocator);
        CHECK(array.TryAppendFormat("{}.Array", name.View()));
        Link(place.View(), array.View());
        Join(name.View());
        if (!from.IsEmpty()) {
            StringBuilder<> element(allocator);
            CHECK(element.TryAppendFormat("{}.Element", name.View()));
            Link(from, element.View());
        }
    }

    void LogValue(StringView value) noexcept {
        Log(StringView(), value);
    }

    // 그래프의 시작 노드다. 실행 핀 ExecuteContext가 있으면 다음 실행 노드는 여기에 이어진다.
    void Entry(StringView pins) noexcept {
        Node("Entry", "FunctionEntry", "", pins);
        From("Entry.ExecuteContext");
    }

    // 그래프의 끝 노드다. 실행 핀이 있으면 지금 줄에 잇는다.
    void Return(StringView pins) noexcept {
        Node("Return", "FunctionReturn", "", pins);
        if (pins.Contains(" exec")) {
            Join("Return");
        }
    }

    // 함수 function을 부르는 노드다. owner는 함수가 든 에셋이고, 실행 핀이 있으면 줄에 잇는다.
    void Call(StringView name, StringView function, StringView pins,
              StringView owner = RigObjectPath) noexcept {
        StringBuilder<> extra(allocator);
        CHECK(extra.TryAppendFormat(
            R"("function": {{"owner": {{"objectPath": "{}"}}, "name": "{}"}}, )", owner, function));
        Node(name, "FunctionReference", "", pins, extra.View());
        if (pins.Contains(" exec")) {
            Join(name);
        }
    }

    // 그래프 path를 접은 노드다. 실행 핀이 있으면 줄에 잇는다.
    void Collapse(StringView name, StringView path, StringView pins) noexcept {
        StringBuilder<> extra(allocator);
        CHECK(extra.TryAppendFormat(R"("graph": "{}", )", path));
        Node(name, "Collapse", "", pins, extra.View());
        if (pins.Contains(" exec")) {
            Join(name);
        }
    }

    // 지금까지의 노드와 연결을 그래프 하나로 담는다.
    void EndGraph(StringView path = "RigVMModel", StringView role = "Event",
                  StringView extra = {}) noexcept {
        CHECK(graphs.TryAppendFormat(
            R"({}{{"path": "{}", "role": "{}", {}"nodes": [{}], "links": [{}]}})",
            graphs.View().IsEmpty() ? StringView() : StringView(","), path, role, extra,
            nodes.View(), links.View()));
        nodes.Clear();
        links.Clear();
    }

    // 지금까지의 노드와 연결을 함수 name으로 담는다. pins는 라이브러리에 있는 노드의 핀이고, 부르는
    // 노드가 적지 않은 입력의 기본값이 된다.
    void EndFunction(StringView name, StringView pins = {}, bool isPublic = true) noexcept {
        StringBuilder<> path(allocator);
        StringBuilder<> extra(allocator);
        CHECK(path.TryAppendFormat("Library|{}", name) &&
              extra.TryAppendFormat(
                  R"("function": {{"name": "{}", "category": "Test", "keywords": "", )"
                  R"("description": "A test function", "isPublic": {}, "pins": [)",
                  name, isPublic ? StringView("true") : StringView("false")));
        AppendPins(extra, pins);
        CHECK(extra.TryAppendFormat(R"(], "variables": [{}]}}, )", locals.View()));
        EndGraph(path.View(), "Function", extra.View());
        locals.Clear();
    }

    void EndCollapse(StringView path) noexcept {
        EndGraph(path, "Collapse");
    }

    Allocator& allocator;
    StringBuilder<> nodes;
    StringBuilder<> links;
    StringBuilder<> variables;
    StringBuilder<> graphs;
    StringBuilder<> locals;
    StringBuilder<> line;
    uint32 nodeCount = 0;
    uint32 logCount = 0;
};

} // namespace rocks::exchange_test
