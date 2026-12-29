#pragma once

#include "ExchangeControlRigTestSupport.h"

#include <ControlRig/ControlRigHierarchy.h>
#include <ControlRig/RigExecuteInput.h>
#include <ControlRig/RigExecuteResult.h>
#include <ControlRig/RigNodeRegistry.h>
#include <ControlRig/RigProgram.h>
#include <ControlRig/RigProgramFile.h>
#include <ControlRig/RigProgramRunner.h>
#include <ControlRigTools/ControlRigCompiler.h>
#include <ControlRigTools/ControlRigDocumentNodeRegistry.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <NodeGraph/GraphDiagnostic.h>
#include <UnrealExchange/ExchangeRigNodeProblem.h>
#include <stdio.h>

// 교환 Control Rig의 그래프를 옮기는 시험이 함께 쓰는 환경이다(Docs/Design/UnrealExchange 27.14절).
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
// 뒤에 []를 붙이면 배열이다. 값은 공백이 없는 JSON이다:
//   text.Node("Pick", "Dispatch", "/Script/RigVM.RigVMDispatch_If",
//             "In Condition bool true; In True double 1; In False double 2; Out Result double");
//
// 실행 노드는 Step이 앞의 것에 이어 붙인다. 갈래를 옮길 때는 From을 부른다. Log는 double 배열 변수
// log에 값을 더하는 노드를 잇는다.
struct RigGraphText {
    explicit RigGraphText(Allocator& allocator) noexcept
        : allocator(allocator), nodes(allocator), links(allocator), variables(allocator),
          graphs(allocator), line(allocator) {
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
        CHECK(variables.TryAppendFormat(R"({}{{"name": "{}", "isPublic": true, "value": {}, )",
                                        variables.View().IsEmpty() ? StringView() : StringView(","),
                                        name, value));
        AppendType(variables, type);
        CHECK(variables.TryAppend("}"));
    }

    void Pin(StringView text, bool isFirst) noexcept {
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

        const StringView direction =
            parts[0] == "In"
                ? StringView("Input")
                : (parts[0] == "Out"
                       ? StringView("Output")
                       : (parts[0] == "IO" ? StringView("IO") : StringView("Visible")));
        CHECK(nodes.TryAppendFormat(R"({}{{"name": "{}", "direction": "{}", )",
                                    isFirst ? StringView() : StringView(", "), parts[1],
                                    direction));
        if (parts[2].StartsWith("exec")) {
            CHECK(nodes.TryAppendFormat(
                R"("isExecute": true, "type": "FRigVMExecutePin", "isArray": {}}})",
                parts[2] == "exec[]" ? StringView("true") : StringView("false")));
            return;
        }

        AppendType(nodes, parts[2]);
        if (!parts[3].IsEmpty()) {
            CHECK(nodes.TryAppendFormat(R"(, "value": {})", parts[3]));
        }

        CHECK(nodes.TryAppend("}"));
    }

    void Node(StringView name, StringView kind, StringView type, StringView pins,
              StringView extra = {}) noexcept {
        CHECK(nodes.TryAppendFormat(
            R"({}{{"name": "{}", "kind": "{}", "type": "{}", "position": [{}, 0], {}"pins": [)",
            nodes.View().IsEmpty() ? StringView() : StringView(",\n"), name, kind, type,
            nodeCount * 200, extra));
        ++nodeCount;
        StringView rest = pins;
        bool isFirst = true;
        while (!rest.IsEmpty()) {
            StringView pin = rest;
            StringView after;
            if (!rest.Split(";", pin, after)) {
                pin = rest;
                after = StringView();
            }

            Pin(pin, isFirst);
            isFirst = false;
            rest = after;
        }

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
    void Get(StringView name, StringView variable, StringView type) noexcept {
        StringBuilder<> extra(allocator);
        StringBuilder<> pins(allocator);
        CHECK(extra.TryAppendFormat(R"("variable": "{}", "isGetter": true, "scope": "Rig", )",
                                    variable));
        CHECK(pins.TryAppendFormat("Out Value {}", type));
        Node(name, "Variable", "", pins.View(), extra.View());
    }

    // 변수를 쓰는 노드를 줄에 잇는다. 입력은 Value다.
    void Set(StringView name, StringView variable, StringView type,
             StringView value = {}) noexcept {
        StringBuilder<> extra(allocator);
        StringBuilder<> pins(allocator);
        CHECK(extra.TryAppendFormat(R"("variable": "{}", "isGetter": false, "scope": "Rig", )",
                                    variable));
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

    // 지금까지의 노드와 연결을 그래프 하나로 담는다.
    void EndGraph(StringView path = "RigVMModel", StringView role = "Event") noexcept {
        CHECK(graphs.TryAppendFormat(
            R"({}{{"path": "{}", "role": "{}", "nodes": [{}], "links": [{}]}})",
            graphs.View().IsEmpty() ? StringView() : StringView(","), path, role, nodes.View(),
            links.View()));
        nodes.Clear();
        links.Clear();
    }

    Allocator& allocator;
    StringBuilder<> nodes;
    StringBuilder<> links;
    StringBuilder<> variables;
    StringBuilder<> graphs;
    StringBuilder<> line;
    uint32 nodeCount = 0;
    uint32 logCount = 0;
};

// 그래프를 옮겨 에셋에 쓰고, 컴파일해 돌린다.
//
//   RigGraphScene scene;
//   scene.text.Event();
//   scene.text.LogValue("2");
//   REQUIRE(scene.Start());
//   CHECK(scene.Logs(2));
struct RigGraphScene : ControlRigImportScene {
    RigGraphScene() noexcept
        : text(allocator), rigNodes(allocator), documentNodes(allocator, names, rigNodes),
          diagnostics(allocator), bytes(allocator), runner(allocator), pose(allocator) {
        ready = ready && RegisterBuiltInRigNodes(rigNodes) && documentNodes.Update();
    }

    // 지금까지의 글을 변환해 에셋에 쓴다. 할당한 것은 이 객체가 갖는다. types는 그래프가 쓰는
    // 구조와 열거형이다.
    bool Import(StringView types = RigGraphTypes) noexcept {
        if (!text.nodes.View().IsEmpty()) {
            text.EndGraph();
        }

        StringBuilder<> graphs(allocator);
        StringBuilder<> variables(allocator);
        CHECK(graphs.TryAppendFormat("[{}]", text.graphs.View()));
        CHECK(variables.TryAppendFormat("[{}]", text.variables.View()));
        return Import(variables.View(), types, graphs.View());
    }

    // JSON 배열 셋으로 준 rig를 변환해 에셋에 쓴다. 준 글은 이 객체보다 오래 살아야 한다.
    bool Import(StringView variables, StringView types, StringView graphs) noexcept {
        attempt.Reset();
        auto made = UniquePtr<ControlRigAttempt>::TryMake(
            allocator, *this,
            ControlRigText{
                .elements = elements, .variables = variables, .types = types, .graphs = graphs},
            Span<const JsonEdit>(), &documentNodes);
        if (!made) {
            return false;
        }

        attempt = Move(made.Value());
        return ready && attempt->Built() && attempt->rig.Write(Registry(), Access(), rig).IsOk();
    }

    bool Compile() noexcept {
        diagnostics.items.Clear();
        const ControlRigCompileInput input{.document = Rig().document,
                                           .variables = Rig().variables.View(),
                                           .registry = documentNodes.Registry(),
                                           .catalog = documentNodes.Catalog(),
                                           .asset = Guid{}};
        const bool isCompiled = CompileControlRigGraph(input, allocator, diagnostics, bytes).IsOk();
        if (!isCompiled) {
            PrintDiagnostics();
        }

        return isCompiled;
    }

    // 옮기지 못한 것 없이 변환하고 돌 준비를 한다. 남은 진단은 없어야 한다.
    bool Start(StringView types = RigGraphTypes) noexcept {
        if (!Import(types) || !attempt->Clean()) {
            PrintWarnings();
            return false;
        }

        return Load() && diagnostics.items.IsEmpty();
    }

    // 쓴 에셋을 컴파일하고 돌 준비를 한다.
    bool Load() noexcept {
        if (!Compile() || !BuildRigHierarchy(Rig(), pose)) {
            return false;
        }

        PrintDiagnostics();
        auto loaded = LoadRigProgram(bytes.View(), rigNodes, names, allocator);
        if (!loaded) {
            return false;
        }

        program = Move(loaded.Value());
        return runner.Create(*program, pose).IsOk();
    }

    void Run(RigEvent event = RigEvent::Forward, StringView name = {}) noexcept {
        RigExecuteInput input;
        input.deltaSeconds = 0.25;
        const uint32 index = program->FindEvent(event, name.IsEmpty() ? Name() : Text(name));
        CHECK(index != RigProgram::NoIndex);
        if (index != RigProgram::NoIndex) {
            CHECK(runner.Execute(index, input).isComplete);
        }
    }

    // log에 적힌 것이 values와 같으면 참이다. 적힌 것은 지운다.
    template <typename... Numbers>
    bool TakeLog(Numbers... values) noexcept {
        const RigValueSlot written = runner.Variable(program->FindVariable(Text("log")));
        const Span<const double> found = written.Values<double>();
        const bool isSame = HasNumbers(found, values...);
        if (!isSame) {
            for (const double number : found) {
                printf("  logged %g\n", number);
            }
        }

        written.Clear();
        return isSame;
    }

    // Forward를 한 번 돌고 적힌 것을 견준다.
    template <typename... Numbers>
    bool Logs(Numbers... values) noexcept {
        Run();
        return TakeLog(values...);
    }

    // UE 노드 node를 까닭 problem으로 옮기지 못했다고 알렸는지다.
    bool Lost(StringView node, ExchangeRigNodeProblem problem) const noexcept {
        for (const ExchangeSettingWarning& warning : attempt->rig.Warnings()) {
            if (warning.code == AssetDiagnosticCode::UntranslatedRigNode && warning.key == node &&
                warning.detail == static_cast<uint64>(problem)) {
                return true;
            }
        }

        return false;
    }

    // 멈춘 rig면 닿는 노드 가운데 옮기지 못한 것의 수다. 아니면 0이다.
    uint64 DisabledCount() const noexcept {
        for (const ExchangeSettingWarning& warning : attempt->rig.Warnings()) {
            if (warning.code == AssetDiagnosticCode::RigDisabled) {
                return warning.detail;
            }
        }

        return 0;
    }

    // 주 그래프에 있는 종류가 key인 노드의 수다.
    usize Count(StringView key) noexcept {
        const Name type = documentNodes.Catalog().FindName(key);
        usize count = 0;
        for (const nodegraph::GraphNode& node : Rig().document.graphs[0].nodes) {
            count += node.type == type ? 1 : 0;
        }

        return count;
    }

    void PrintDiagnostics() const noexcept {
        for (const nodegraph::GraphDiagnostic& each : diagnostics.items) {
            const StringView message = each.message.View();
            printf("  %u: %.*s\n", each.code, static_cast<int>(message.ByteCount()),
                   message.Data());
        }
    }

    void PrintWarnings() const noexcept {
        if (!attempt || !attempt->Built()) {
            printf("  the rig was not built\n");
            return;
        }

        for (const ExchangeSettingWarning& warning : attempt->rig.Warnings()) {
            printf("  %s: %.*s (%llu)\n", AssetDiagnosticName(warning.code),
                   static_cast<int>(warning.key.ByteCount()), warning.key.Data(),
                   static_cast<unsigned long long>(warning.detail));
        }
    }

    // 만들 rig의 요소다. Import 앞에서 바꾼다.
    StringView elements = R"([{"type": "Bone", "name": "root"}])";
    RigGraphText text;
    RigNodeRegistry rigNodes;
    ControlRigDocumentNodeRegistry documentNodes;
    UniquePtr<ControlRigAttempt> attempt;
    nodegraph::GraphDiagnosticList diagnostics;
    Array<uint8> bytes;
    SharedPtr<const RigProgram> program;
    RigProgramRunner runner;
    RigHierarchy pose;
};

} // namespace rocks::exchange_test
