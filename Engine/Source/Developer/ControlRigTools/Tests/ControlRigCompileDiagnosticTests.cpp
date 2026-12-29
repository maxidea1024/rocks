#include <Base/InitializerList.h>
#include <ControlRigTools/Tests/ControlRigCompileTestScene.h>

#include <ControlRig/RigArray.h>
#include <ControlRig/RigProgramLimits.h>
#include <Core/Text/StringBuilder.h>
#include <NodeGraph/GraphDocument.h>

using namespace rocks;
using namespace rocks::rig_tools_test;

namespace {

// 노드의 서술에서 사라졌지만 연결이 남은 핀을 적는다. 편집기가 속성을 바꿀 때 하는 일이다.
void Retain(CompileScene& scene, Guid node, StringView pin,
            nodegraph::PinDirection direction) noexcept {
    nodegraph::RetainedPin retained(scene.env.allocator);
    retained.key = scene.env.N(pin);
    retained.direction = direction;
    CHECK(scene.Node(node).retainedPins.TryPushBack(Move(retained)));
}

// 문서의 불변식을 어겼는지다. 규칙의 번호로 알린다.
bool BreaksDocument(CompileScene& scene, Guid node) noexcept {
    return scene.Compile() == ErrorCode::InvalidArgument && scene.diagnostics.items.Size() == 1 &&
           scene.diagnostics.items[0].node == node &&
           scene.diagnostics.items[0].code ==
               static_cast<uint32>(nodegraph::GraphInvariant::NodeTypeData);
}

} // namespace

// 컴파일 진단마다 하나씩이다(Docs/Design/ControlRig 8.7절). FailsWith는 진단이 그것 하나뿐인지
// 본다.

TEST(ControlRigCompileDiagnostic_Documents) {
    ToolsEnv env;
    REQUIRE(env.ready);
    {
        CompileScene scene(env);
        scene.document.domain = env.N("Material");
        CHECK(scene.FailsWith(Code::WrongDomain));
    }
    {
        // 불변식을 어긴 문서는 NodeGraph의 규칙 번호로 알린다.
        CompileScene scene(env);
        scene.Connect(scene.lineNode, "Then", Guid{1, 2}, "Execute");
        CHECK(scene.Compile() == ErrorCode::InvalidArgument);
        REQUIRE(scene.diagnostics.items.Size() == 1);
        CHECK(scene.diagnostics.items[0].code < 1000);
    }
}

TEST(ControlRigCompileDiagnostic_Nodes) {
    ToolsEnv env;
    REQUIRE(env.ready);
    {
        CompileScene scene(env);
        CHECK(scene.FailsWith(Code::UnknownNodeType, scene.Step("Test.Missing")));
    }
    {
        CompileScene scene(env);
        const Guid node = scene.Step("Test.Renewed");
        scene.Node(node).typeSchemaVersion = 1;
        CHECK(scene.FailsWith(Code::NodeVersionMismatch, node));
    }
    {
        // 핀의 수가 상한을 넘는다.
        CompileScene scene(env);
        CHECK(BreaksDocument(scene, scene.Step(ControlRigSequenceNodeKey, env.PinCount(65))));
    }
    {
        // 속성의 바이트가 깨졌다.
        CompileScene scene(env);
        const Guid node = scene.Step(ControlRigCallEventNodeKey);
        scene.Node(node).properties.bytes.Clear();
        CHECK(scene.Node(node).properties.bytes.TryPushBack(uint8(255)));
        CHECK(BreaksDocument(scene, node));
    }
    {
        // 핀은 나오지만 설정을 읽지 못한다. 게임이 로드할 때 실패할 것을 미리 안다.
        CompileScene scene(env);
        const Guid node = scene.Add("Test.Picky", env.PinCount(13));
        scene.Log(node, "Result");
        CHECK(scene.FailsWith(Code::InvalidProperties, node));
    }
    {
        CompileScene scene(env);
        const Guid node = scene.Step(ControlRigSwitchNodeKey, env.SwitchEnum("rocks::Missing"));
        CHECK(scene.FailsWith(Code::UnknownEnum, node));
    }
}

TEST(ControlRigCompileDiagnostic_Pins) {
    ToolsEnv env;
    REQUIRE(env.ready);
    {
        CompileScene scene(env);
        const Guid node = scene.LogNode();
        const double numbers[] = {1.0, 2.0};
        scene.SetPin(node, "Value", numbers);
        CHECK(scene.FailsWith(Code::InvalidPinValue, node, "Value"));
    }
    {
        // 없는 열거자다.
        CompileScene scene(env);
        const Guid node = scene.Step(ControlRigSwitchNodeKey, env.SwitchEnum(OrderEnumName));
        scene.SetNumber(node, "Value", 77.0);
        scene.From(node, "Default");
        scene.Log(1.0);
        CHECK(scene.FailsWith(Code::InvalidPinValue, node, "Value"));
    }
    {
        // 속성이 바뀌어 사라진 핀에 연결이 남았다.
        CompileScene scene(env);
        const Guid select = scene.Add(ControlRigSelectNodeKey, env.PinCount(2));
        scene.Connect(scene.Add("Test.Probe"), "Result", select, "Value0");
        scene.Connect(scene.Add("Test.Probe"), "Result", select, "Value5");
        scene.Log(select, "Result");
        Retain(scene, select, "Value5", nodegraph::PinDirection::Input);
        CHECK(scene.FailsWith(Code::RetainedPinConnected, select, "Value5"));
    }
    {
        // 사라진 출력에서 온다.
        CompileScene scene(env);
        const Guid probe = scene.Add("Test.Probe");
        scene.Log(probe, "Gone");
        Retain(scene, probe, "Gone", nodegraph::PinDirection::Output);
        CHECK(scene.FailsWith(Code::RetainedPinConnected, probe, "Gone"));
    }
}

TEST(ControlRigCompileDiagnostic_Connections) {
    ToolsEnv env;
    REQUIRE(env.ready);
    {
        CompileScene scene(env);
        const Guid log = scene.Log(scene.Add("Test.Source"), "Vec3");
        CHECK(scene.FailsWith(Code::TypeMismatch, log, "Value"));
    }
    {
        // 값 출력을 실행 입력에 잇는다.
        CompileScene scene(env);
        const Guid choose = scene.Step(ControlRigBranchNodeKey);
        scene.Connect(choose, "True", choose, "Condition");
        CHECK(scene.FailsWith(Code::ExecutionMismatch, choose, "Condition"));
    }
    {
        CompileScene scene(env);
        const Guid line = scene.lineNode;
        scene.Log(1.0);
        scene.From(line, "Then");
        scene.Log(2.0);
        CHECK(scene.FailsWith(Code::ExecutionForked, line, "Then"));
    }
    {
        CompileScene scene(env);
        const Guid first = scene.Add("Test.Add");
        const Guid second = scene.Add("Test.Add");
        scene.Connect(first, "Result", second, "A");
        scene.Connect(second, "Result", first, "A");
        scene.Log(first, "Result");
        CHECK(scene.Compile() == ErrorCode::InvalidArgument);
        REQUIRE(scene.diagnostics.items.Size() == 1);
        CHECK(scene.diagnostics.items[0].code == static_cast<uint32>(Code::Cycle));
    }
    {
        // 뒤에 도는 노드의 값을 읽는 것도 순환이다.
        CompileScene scene(env);
        const Guid first = scene.LogNode();
        const Guid count = scene.Step("Test.Count");
        scene.Connect(count, "Count", first, "Value");
        CHECK(scene.Compile() == ErrorCode::InvalidArgument);
        REQUIRE(scene.diagnostics.items.Size() == 1);
        CHECK(scene.diagnostics.items[0].code == static_cast<uint32>(Code::Cycle));
    }
}

TEST(ControlRigCompileDiagnostic_AnyTypes) {
    ToolsEnv env;
    REQUIRE(env.ready);
    {
        CompileScene scene(env);
        const Guid loop = scene.Step(ControlRigForEachNodeKey);
        CHECK(scene.FailsWith(Code::AnyTypeUnknown, loop));
    }
    {
        CompileScene scene(env);
        const Guid source = scene.Add("Test.Source");
        const Guid choose = scene.Add(ControlRigIfNodeKey);
        scene.Connect(source, "Vec3", choose, "True");
        scene.Connect(source, "Name", choose, "False");
        const Guid log = scene.Log(choose, "Result");
        // 이어진 타입마다 하나다.
        CHECK(scene.Compile() == ErrorCode::InvalidArgument);
        CHECK(scene.diagnostics.items.Size() == 3);
        CHECK(scene.Has(Code::AnyTypeConflict, choose, "True"));
        CHECK(scene.Has(Code::AnyTypeConflict, choose, "False"));
        CHECK(scene.Has(Code::AnyTypeConflict, log, "Value"));
    }
    {
        // 배열과 값이 섞였다.
        CompileScene scene(env);
        const Guid source = scene.Add("Test.Source");
        const Guid choose = scene.Add(ControlRigIfNodeKey);
        scene.Connect(source, "Floats", choose, "True");
        const Guid log = scene.Log(choose, "Result");
        CHECK(scene.Compile() == ErrorCode::InvalidArgument);
        CHECK(scene.diagnostics.items.Size() == 2);
        CHECK(scene.Has(Code::AnyTypeConflict, choose, "True"));
        CHECK(scene.Has(Code::AnyTypeConflict, log, "Value"));
    }
}

TEST(ControlRigCompileDiagnostic_Events) {
    ToolsEnv env;
    REQUIRE(env.ready);
    {
        CompileScene scene(env);
        (void)scene.Add(ControlRigForwardNodeKey);
        CHECK(scene.Compile() == ErrorCode::InvalidArgument);
        REQUIRE(scene.diagnostics.items.Size() == 1);
        CHECK(scene.diagnostics.items[0].code == static_cast<uint32>(Code::DuplicateEvent));
    }
    {
        CompileScene scene(env);
        (void)scene.Add(ControlRigNamedEventNodeKey, env.EventName("Same"));
        (void)scene.Add(ControlRigNamedEventNodeKey, env.EventName("same"));
        CHECK(scene.Compile() == ErrorCode::InvalidArgument);
        REQUIRE(scene.diagnostics.items.Size() == 1);
        CHECK(scene.diagnostics.items[0].code == static_cast<uint32>(Code::DuplicateEvent));
    }
    {
        CompileScene scene(env);
        CHECK(scene.FailsWith(Code::EmptyEventName, scene.Add(ControlRigNamedEventNodeKey)));
    }
    {
        CompileScene scene(env);
        CHECK(scene.FailsWith(Code::EmptyEventName, scene.Step(ControlRigCallEventNodeKey)));
    }
    {
        CompileScene scene(env);
        const Guid call = scene.Step(ControlRigCallEventNodeKey, env.EventName("Missing"));
        CHECK(scene.FailsWith(Code::UnknownEvent, call));
    }
    {
        // 자기를 부른다.
        CompileScene scene(env);
        scene.From(scene.Add(ControlRigNamedEventNodeKey, env.EventName("Loop")), "Then");
        const Guid call = scene.Step(ControlRigCallEventNodeKey, env.EventName("Loop"));
        CHECK(scene.FailsWith(Code::EventCycle, call));
    }
}

// 이벤트가 이벤트를 부르는 깊이의 상한이다. 부르는 차례와 이름의 차례가 달라도 같다.
TEST(ControlRigCompileDiagnostic_EventDepth) {
    ToolsEnv env;
    REQUIRE(env.ready);
    for (const bool isReversed : {false, true}) {
        for (const uint32 count : {15u, 16u}) {
            CompileScene scene(env);
            const auto name = [&](uint32 index) noexcept {
                StringBuilder<> text(env.allocator);
                CHECK(text.TryAppendFormat("Event{}", isReversed ? 100 - index : 100 + index));
                return env.EventName(text.View());
            };
            (void)scene.Step(ControlRigCallEventNodeKey, name(0));
            // 두 번 불러도 깊이는 같다.
            (void)scene.Step(ControlRigCallEventNodeKey, name(0));
            for (uint32 index = 0; index < count; ++index) {
                scene.From(scene.Add(ControlRigNamedEventNodeKey, name(index)), "Then");
                if (index + 1 < count) {
                    (void)scene.Step(ControlRigCallEventNodeKey, name(index + 1));
                } else {
                    scene.Log(1.0);
                }
            }

            if (count == 15) {
                REQUIRE(scene.Start());
                CHECK(scene.Logs(1.0, 1.0));
                continue;
            }

            CHECK(scene.Compile() == ErrorCode::InvalidArgument);
            REQUIRE(scene.diagnostics.items.Size() == 1);
            CHECK(scene.diagnostics.items[0].code == static_cast<uint32>(Code::ProgramTooLarge));
        }
    }
}

TEST(ControlRigCompileDiagnostic_Variables) {
    ToolsEnv env;
    REQUIRE(env.ready);
    {
        CompileScene scene(env);
        scene.AddVariable("", RigValueType::Float);
        CHECK(scene.FailsWith(Code::InvalidVariable));
    }
    {
        CompileScene scene(env);
        scene.AddVariable("LOG", RigValueType::Float);
        CHECK(scene.FailsWith(Code::DuplicateVariable, Guid{}, "log"));
    }
    {
        CompileScene scene(env);
        scene.AddVariable("place", RigValueType::Vec3, false, Span<const double>({1.0}));
        CHECK(scene.FailsWith(Code::InvalidVariable, Guid{}, "place"));
    }
    {
        CompileScene scene(env);
        scene.AddVariable("bad", static_cast<RigValueType>(99));
        CHECK(scene.FailsWith(Code::InvalidVariable, Guid{}, "bad"));
    }
    {
        CompileScene scene(env);
        scene.AddVariable("order", RigValueType::Enum);
        scene.variables[1].enumType = env.N("rocks::Missing");
        CHECK(scene.FailsWith(Code::UnknownEnum, Guid{}, "order"));
        scene.variables[1].enumType = env.N(OrderEnumName);
        CHECK(scene.variables[1].defaultValue.numbers.TryPushBack(77.0));
        CHECK(scene.FailsWith(Code::InvalidVariable, Guid{}, "order"));
        scene.variables[1].defaultValue.numbers[0] = 2.0;
        REQUIRE(scene.Start());
        CHECK(scene.Variable("order").Get<int32>() == 2);
    }
    {
        CompileScene scene(env);
        const Guid get = scene.Get("missing", RigValueType::Float);
        scene.Log(get, "Value");
        CHECK(scene.FailsWith(Code::UnknownVariable, get));
    }
    {
        CompileScene scene(env);
        const Guid set = scene.Step(ControlRigSetVariableNodeKey);
        CHECK(scene.FailsWith(Code::UnknownVariable, set));
    }
    {
        CompileScene scene(env);
        scene.AddVariable("whole", RigValueType::Int);
        const Guid get = scene.Get("whole", RigValueType::Float);
        scene.Log(get, "Value");
        CHECK(scene.FailsWith(Code::VariableTypeMismatch, get));
        // 배열인지도 본다.
        const Guid list = scene.Get("log", RigValueType::Float);
        scene.Node(get).properties.bytes.Clear();
        CHECK(scene.Node(get).properties.bytes.TryAppend(scene.Node(list).properties.bytes.View()));
        CHECK(scene.FailsWith(Code::VariableTypeMismatch, get));
    }
}

TEST(ControlRigCompileDiagnostic_Execution) {
    ToolsEnv env;
    REQUIRE(env.ready);
    {
        CompileScene scene(env);
        CHECK(scene.FailsWith(Code::OutsideLoop, scene.Step(ControlRigBreakNodeKey)));
    }
    {
        // 반복이 끝난 뒤의 줄은 몸통이 아니다.
        CompileScene scene(env);
        const Guid loop = scene.Step(ControlRigForLoopNodeKey);
        scene.From(loop, "Completed");
        CHECK(scene.FailsWith(Code::OutsideLoop, scene.Step(ControlRigContinueNodeKey)));
    }
    {
        // 다른 이벤트의 값이다.
        CompileScene scene(env);
        const Guid count = scene.Step("Test.Count");
        scene.From(scene.Add(ControlRigBackwardNodeKey), "Then");
        const Guid log = scene.Log(count, "Count");
        CHECK(scene.FailsWith(Code::ValueNotReady, log, "Value"));
    }
    {
        // 앞의 갈래가 뒤의 갈래의 값을 읽는다.
        CompileScene scene(env);
        const Guid sequence = scene.Step(ControlRigSequenceNodeKey);
        scene.From(sequence, "Then1");
        const Guid count = scene.Step("Test.Count");
        scene.From(sequence, "Then0");
        const Guid log = scene.Log(count, "Count");
        CHECK(scene.FailsWith(Code::ValueNotReady, log, "Value"));
    }
    {
        // 실행 줄에 없는 노드의 값이다. 그 노드의 경고가 함께 있다.
        CompileScene scene(env);
        const Guid count = scene.Add("Test.Count");
        const Guid log = scene.Log(count, "Count");
        CHECK(scene.Compile() == ErrorCode::InvalidArgument);
        CHECK(scene.diagnostics.items.Size() == 2);
        CHECK(scene.Has(Code::ValueNotReady, log, "Value"));
        CHECK(scene.Has(Code::NodeNotExecuted, count));
    }
    {
        CompileScene scene(env);
        const Guid loose = scene.Add("Test.Append");
        REQUIRE(scene.Start(1));
        CHECK(scene.Has(Code::NodeNotExecuted, loose));
    }
}

TEST(ControlRigCompileDiagnostic_LoopDepth) {
    ToolsEnv env;
    REQUIRE(env.ready);
    for (const uint32 depth : {16u, 17u}) {
        CompileScene scene(env);
        Guid last{};
        for (uint32 index = 0; index < depth; ++index) {
            last = scene.Step(ControlRigForLoopNodeKey);
            scene.SetNumber(last, "Count", 1.0);
            scene.From(last, "Body");
        }

        scene.Log(1.0);
        if (depth == 16) {
            REQUIRE(scene.Start());
            CHECK(scene.Logs(1.0));
        } else {
            CHECK(scene.FailsWith(Code::LoopTooDeep, last));
        }
    }
}

TEST(ControlRigCompileDiagnostic_Nesting) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    for (uint32 index = 0; index < 1000; ++index) {
        scene.From(scene.Step(ControlRigBranchNodeKey), "True");
    }

    scene.Log(1.0);
    CHECK(scene.Compile() == ErrorCode::InvalidArgument);
    REQUIRE(scene.diagnostics.items.Size() == 1);
    CHECK(scene.diagnostics.items[0].code == static_cast<uint32>(Code::ProgramTooLarge));
}

// 같은 기본값을 가진 큰 배열 여럿은 상수 하나로 합쳐진다. 그래도 인스턴스는 변수마다 갖는다.
TEST(ControlRigCompileDiagnostic_VariableValues) {
    ToolsEnv env;
    REQUIRE(env.ready);
    Array<double> numbers(env.allocator);
    REQUIRE(numbers.TryResize(static_cast<usize>(RigArray::MaxCount)));
    const uint32 fitting = RigProgramLimits::Numbers / RigArray::MaxCount;
    for (const uint32 count : {fitting, fitting + 1}) {
        CompileScene scene(env);
        for (uint32 index = 0; index < count; ++index) {
            StringBuilder<> name(env.allocator);
            REQUIRE(name.TryAppendFormat("weights{}", index));
            scene.AddVariable(name.View(), RigValueType::Float, true, numbers.View());
        }

        if (count == fitting) {
            CHECK(scene.Compile() == ErrorCode::None);
            continue;
        }

        CHECK(scene.Compile() == ErrorCode::InvalidArgument);
        REQUIRE(scene.diagnostics.items.Size() == 1);
        CHECK(scene.diagnostics.items[0].code == static_cast<uint32>(Code::ProgramTooLarge));
    }
}

TEST(ControlRigCompileDiagnostic_UnknownElements) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CompileScene scene(env);
    scene.AddBone("hand");
    const Guid known = scene.ReadBone("hand");
    const Guid unknown = scene.ReadBone("foot");
    const Guid empty = scene.Add("Test.ReadPlace");
    // 종류가 다르면 다른 요소다.
    const Guid control = scene.Add("Test.ReadPlace");
    scene.SetElement(control, "Item", RigElementKind::Control, "hand");
    for (const Guid node : {known, unknown, empty, control}) {
        scene.Log(node, "Place.X");
    }

    REQUIRE(scene.Start(2));
    CHECK(scene.Has(Code::UnknownElement, unknown, "Item"));
    CHECK(scene.Has(Code::UnknownElement, control, "Item"));
    // 계층을 주지 않으면 보지 않는다.
    ControlRigCompileInput input = scene.Input();
    input.hierarchy = nullptr;
    scene.diagnostics.items.Clear();
    CHECK(CompileControlRigGraph(input, env.allocator, scene.diagnostics, scene.bytes));
    CHECK(scene.diagnostics.items.IsEmpty());
}
