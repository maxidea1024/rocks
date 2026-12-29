#pragma once

#include <ControlRig/Tests/RigTestHierarchy.h>
#include <ControlRigTools/Tests/ControlRigFunctionGraph.h>
#include <ControlRigTools/Tests/ControlRigToolsTestEnv.h>

#include <ControlRig/ControlRigVariable.h>
#include <ControlRig/RigExecuteInput.h>
#include <ControlRig/RigExecuteResult.h>
#include <ControlRig/RigHierarchy.h>
#include <ControlRig/RigHierarchyBuilder.h>
#include <ControlRig/RigProgram.h>
#include <ControlRig/RigProgramFile.h>
#include <ControlRig/RigProgramRunner.h>
#include <ControlRig/RigProgramTables.h>
#include <ControlRigTools/ControlRigCompiler.h>
#include <ControlRigTools/ControlRigFunctionSource.h>
#include <ControlRigTools/ControlRigSourceMap.h>
#include <Core/Memory/SharedPtr.h>
#include <NodeGraph/GraphDiagnostic.h>

#include <stdio.h>

namespace rocks::rig_tools_test {

inline constexpr Guid RigAssetId{0x5249474153534554ull, 1};

// 그래프를 컴파일하고 실제로 돌려 보는 장면이다. 실행한 차례와 값은 Float 배열 변수 log에 적는다.
//
// 실행 노드는 Step과 Log가 앞의 것에 이어 붙인다. 갈라지는 노드의 다른 출력으로 옮길 때는 From을
// 부른다.
struct CompileScene : GraphScene {
    explicit CompileScene(ToolsEnv& environment) noexcept
        : GraphScene(environment), variables(environment.allocator),
          hierarchy(environment.allocator), builder(hierarchy), diagnostics(environment.allocator),
          bytes(environment.allocator), map(environment.allocator), runner(environment.allocator) {
        AddVariable("log", RigValueType::Float, true);
        From(Add(ControlRigForwardNodeKey), "Then");
    }

    void AddVariable(StringView name, RigValueType type, bool isArray = false,
                     Span<const double> numbers = {}) noexcept {
        ControlRigVariable variable(env.allocator);
        variable.name = env.N(name);
        variable.type = type;
        variable.isArray = isArray;
        CHECK(variable.defaultValue.numbers.TryAppend(numbers));
        CHECK(variables.TryPushBack(Move(variable)));
    }

    // 다음 실행 노드는 node의 pin에 이어진다.
    void From(Guid node, StringView pin) noexcept {
        lineNode = node;
        linePin = pin;
    }

    Guid Join(Guid node, StringView next = "Then") noexcept {
        Connect(lineNode, linePin, node, "Execute");
        From(node, next);
        return node;
    }

    Guid Step(StringView type) noexcept {
        return Join(Add(type));
    }

    Guid Step(StringView type, const Array<uint8>& properties) noexcept {
        return Join(Add(type, properties));
    }

    Guid Get(StringView name, RigValueType type, bool isArray = false) noexcept {
        return Add(ControlRigGetVariableNodeKey, env.Variable(name, type, isArray));
    }

    Guid Set(StringView name, RigValueType type, bool isArray = false) noexcept {
        return Step(ControlRigSetVariableNodeKey, env.Variable(name, type, isArray));
    }

    void SetNumber(Guid node, StringView pin, double value) noexcept {
        SetPin(node, pin, Span<const double>(&value, 1));
    }

    // 변수에 값을 넣는 노드를 잇는다.
    Guid SetTo(StringView name, double value) noexcept {
        const Guid node = Set(name, RigValueType::Float);
        SetNumber(node, "Value", value);
        return node;
    }

    // log에 값을 더하는 노드를 잇는다.
    Guid LogNode() noexcept {
        const Guid node = Step("Test.Append");
        Connect(Get("log", RigValueType::Float, true), "Value", node, "Values");
        return node;
    }

    Guid Log(double value) noexcept {
        const Guid node = LogNode();
        SetNumber(node, "Value", value);
        return node;
    }

    Guid Log(Guid from, StringView pin) noexcept {
        const Guid node = LogNode();
        Connect(from, pin, node, "Value");
        return node;
    }

    // name 본의 자리를 (x, 0, 0)으로 옮기는 노드를 잇는다.
    Guid MoveBone(StringView name, double x) noexcept {
        const Guid node = Step("Test.Place");
        SetElement(node, "Item", RigElementKind::Bone, name);
        const double place[] = {x, 0.0, 0.0};
        SetPin(node, "Place", place);
        return node;
    }

    // name 본의 자리를 읽는 값 노드다. 출력은 Place이고 X는 Place.X다.
    Guid ReadBone(StringView name) noexcept {
        const Guid node = Add("Test.ReadPlace");
        SetElement(node, "Item", RigElementKind::Bone, name);
        return node;
    }

    void SetElement(Guid node, StringView pin, RigElementKind kind, StringView name) noexcept {
        const double number = static_cast<double>(kind);
        SetPin(node, pin, Span<const double>(&number, 1), Span<const StringView>(&name, 1));
    }

    void AddBone(StringView name) noexcept {
        CHECK(builder.AddBone(env.N(name), RigHierarchy::NoElement, Transform3d::Identity()));
    }

    ControlRigCompileInput Input() const noexcept {
        return ControlRigCompileInput{.document = document,
                                      .variables = variables.View(),
                                      .hierarchy = &hierarchy,
                                      .registry = env.documentNodes.Registry(),
                                      .catalog = env.Catalog(),
                                      .asset = RigAssetId,
                                      .debugNodes = debugNodes,
                                      .functions = functions,
                                      .reportsUnusedErrors = reportsUnusedErrors};
    }

    Result<void> Compile(Allocator& allocator) noexcept {
        diagnostics.items.Clear();
        return CompileControlRigGraph(Input(), allocator, diagnostics, bytes, &map);
    }

    ErrorCode Compile() noexcept {
        RecordCalls(*this, RigAssetId, functions);
        Canonicalize();
        return Compile(env.allocator).Error();
    }

    // 컴파일하고 돌 준비를 한다. 진단이 warnings개보다 많으면 거짓이다.
    bool Start(usize warnings = 0) noexcept {
        const ErrorCode compiled = Compile();
        if (compiled != ErrorCode::None || diagnostics.items.Size() != warnings) {
            PrintDiagnostics();

            return false;
        }

        auto loaded = LoadRigProgram(bytes.View(), env.nodes, env.names, env.allocator);
        if (!loaded) {
            return false;
        }

        program = Move(loaded.Value());
        return runner.Create(*program, hierarchy).IsOk();
    }

    RigExecuteResult Run(RigEvent event = RigEvent::Forward, StringView name = {}) noexcept {
        RigExecuteInput input;
        input.deltaSeconds = 0.25;
        input.collision = collision;
        const uint32 index = program->FindEvent(event, name.IsEmpty() ? Name() : env.N(name));
        CHECK(index != RigProgram::NoIndex);
        RigExecuteResult result = runner.Execute(index, input);
        CHECK(result.isComplete);
        return result;
    }

    RigValueSlot Variable(StringView name) noexcept {
        return runner.Variable(program->FindVariable(env.N(name)));
    }

    // 지금까지 적힌 것이 values와 같으면 참이다. 적힌 것은 지운다.
    template <typename... Numbers>
    bool TakeLog(Numbers... values) noexcept {
        const double expected[] = {0.0, static_cast<double>(values)...};
        const RigValueSlot written = Variable("log");
        const Span<const double> found = written.Values<double>();
        bool isSame = found.Size() == sizeof...(values);
        for (usize index = 0; isSame && index < found.Size(); ++index) {
            isSame = found[index] == expected[index + 1];
        }

        written.Clear();
        return isSame;
    }

    // Forward를 한 번 돌고 적힌 것을 견준다.
    template <typename... Numbers>
    bool Logs(Numbers... values) noexcept {
        (void)Run();
        return TakeLog(values...);
    }

    // 컴파일한 프로그램에 든 key 노드의 수다.
    usize CountNodes(StringView key) noexcept {
        RigProgramFile file(env.allocator);
        CHECK(file.Read(bytes.View(), env.names));
        usize count = 0;
        for (const RigProgramNode& node : file.Tables().nodes) {
            count += node.key == key ? 1 : 0;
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

    // node의 pin에 code가 하나 있는지다.
    bool Has(Code code, Guid node = Guid{}, StringView pin = {}) noexcept {
        usize count = 0;
        for (const nodegraph::GraphDiagnostic& each : diagnostics.items) {
            count += each.code == static_cast<uint32>(code) && each.node == node &&
                             each.pin == (pin.IsEmpty() ? Name() : env.N(pin)) &&
                             each.asset == RigAssetId && !each.message.IsEmpty()
                         ? 1
                         : 0;
        }

        return count == 1;
    }

    // 컴파일이 실패하고 진단이 code 하나뿐인지다.
    bool FailsWith(Code code, Guid node = Guid{}, StringView pin = {}) noexcept {
        const bool failed = Compile() == ErrorCode::InvalidArgument;
        const bool found =
            Has(code, node, pin) && diagnostics.items.Size() == 1 &&
            diagnostics.items[0].severity == nodegraph::GraphDiagnosticSeverity::Error;
        if (!failed || !found) {
            PrintDiagnostics();
        }

        return failed && found && bytes.IsEmpty() && map.nodes.IsEmpty() &&
               map.instructions.IsEmpty();
    }

    // 같은 문서의 함수를 부르는 노드를 실행 줄에 잇는다.
    Guid Call(uint64 function, Guid rig = Guid{}, Span<const VariableLink> links = {}) noexcept {
        return Join(AddCall(function, rig, links));
    }

    Guid AddCall(uint64 function, Guid rig = Guid{}, Span<const VariableLink> links = {}) noexcept {
        return Add(ControlRigCallFunctionNodeKey,
                   CallFunctionProperties(env, FunctionId(function), rig, links));
    }

    ControlRigDebugNodes debugNodes = ControlRigDebugNodes::Keep;
    const ControlRigFunctionSource* functions = nullptr;
    bool reportsUnusedErrors = false;
    const CollisionQuery* collision = nullptr;
    Array<ControlRigVariable> variables;
    RigHierarchy hierarchy;
    RigHierarchyBuilder builder;
    nodegraph::GraphDiagnosticList diagnostics;
    Array<uint8> bytes;
    ControlRigSourceMap map;
    SharedPtr<const RigProgram> program;
    RigProgramRunner runner;
    Guid lineNode;
    StringView linePin;
};

} // namespace rocks::rig_tools_test
