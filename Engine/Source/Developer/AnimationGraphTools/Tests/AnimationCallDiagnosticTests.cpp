#include "AnimationCallTestScene.h"

#include <AnimationGraph/AnimationProgramLimits.h>
#include <AnimationGraph/Nodes/AnimationSyncMarkerProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSyncMarkerProperties.h>
#include <Base/InitializerList.h>

// 입력 pose와 그래프 부르기의 컴파일과 진단이다(Docs/Design/AnimationGraph 19.2·19.3절).
namespace animation_call_diagnostic_tests {

using namespace animation_graph_tools_test;

constexpr StringView Base[] = {"Base"};
constexpr StringView BaseAndAim[] = {"Base", "Aim"};
constexpr CallPin SpeedPin[] = {{"Speed", AnimationValueType::Float}};

// name인 입력 pose를 결과에 이은 문서다.
Guid ShowInput(GraphScene& scene, StringView name) noexcept {
    const Guid input = scene.Add(AnimationInputPoseNodeKey, InputPoseName(scene.env, name));
    scene.Connect(input, "Pose", scene.Add(AnimationOutputNodeKey), "Result");
    return input;
}

TEST(AnimationCallCompile_Program) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CallDocument scene(env);
    scene.Takes("Aim");
    scene.Takes("Base");
    scene.TakesValue("Speed", AnimationValueType::Float);
    scene.TakesValue("Unused", AnimationValueType::Bool);
    const Guid call = scene.ShowCall(BaseAndAim, SpeedPin);
    scene.SetPin(call, "Speed", env.FloatValue(3.0f));
    REQUIRE(scene.IsQuiet());
    const auto data = scene.Load();
    const AnimationGraphProgram& program = *data->program;
    REQUIRE(program.Calls().Size() == 1 && program.References().Size() == 1);
    CHECK(program.References()[0].kind == AnimationReferenceKind::Graph &&
          program.References()[0].asset == CalledGraphId);
    CHECK(program.Poses().Size() == 4);
}

TEST(AnimationCallCompile_InputPoses) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    (void)ShowInput(scene, "Base");
    REQUIRE(scene.Compile());
    CHECK(scene.diagnostics.items.IsEmpty());
    const auto data = scene.Load();
    REQUIRE(data);
    CHECK(data->program->InputPoses().Size() == 1);
}

// 노드를 더한 순서가 달라도 같은 프로그램이다.
TEST(AnimationCallCompile_OrderDoesNotMatter) {
    ToolsEnv env;
    REQUIRE(env.ready);
    Array<uint8> first(env.Memory());
    for (const bool reversed : {false, true}) {
        CallDocument scene(env);
        AnimationGraphSignature other(env.Memory());
        scene.AddCalled(OtherCalledGraphId, other);
        const auto call = [&](uint64 id, Guid graph, StringView name) noexcept {
            scene.SetNextId(id);
            return scene.Add(AnimationCallGraphNodeKey, CallOf(env, graph, {}, {}, name));
        };
        Guid left;
        Guid right;
        if (reversed) {
            right = call(20, OtherCalledGraphId, "Right");
            left = call(10, CalledGraphId, "Left");
        } else {
            left = call(10, CalledGraphId, "Left");
            right = call(20, OtherCalledGraphId, "Right");
        }

        scene.SetNextId(30);
        const Guid blend = scene.Add(AnimationTwoWayBlendNodeKey);
        scene.Connect(left, CallOutputPin, blend, "A");
        scene.Connect(right, CallOutputPin, blend, "B");
        scene.Show(blend);
        REQUIRE(scene.IsQuiet());
        if (reversed) {
            CHECK(asset_test::SameBytes(first.View(), scene.program.View()));
        } else {
            first = asset_test::Copy(env.Memory(), scene.program.View());
        }
    }
}

TEST(AnimationCallDiagnostics_InputPoseNames) {
    ToolsEnv env;
    REQUIRE(env.ready);
    {
        GraphScene scene(env);
        const Guid input = ShowInput(scene, "");
        CHECK(scene.FailsOnlyWith(Code::EmptyName, input));
    }

    {
        GraphScene scene(env);
        const Guid input = ShowInput(scene, "Base/Aim");
        CHECK(scene.FailsOnlyWith(Code::InvalidPathName, input));
    }

    {
        // 이어지지 않은 입력 pose도 부르는 쪽의 핀이 된다.
        GraphScene scene(env);
        (void)ShowInput(scene, "Base");
        const Guid second = scene.Add(AnimationInputPoseNodeKey, InputPoseName(env, "Base"));
        CHECK(scene.FailsOnlyWith(Code::DuplicateInputPose, second));
    }

    {
        GraphScene scene(env);
        scene.AddParameter("Base", AnimationValueType::Float);
        const Guid input = ShowInput(scene, "Base");
        CHECK(scene.FailsOnlyWith(Code::DuplicateInputPose, input));
    }
}

TEST(AnimationCallDiagnostics_Names) {
    ToolsEnv env;
    REQUIRE(env.ready);
    struct Case {
        StringView name;
        Code code;
    };

    for (const Case& each :
         {Case{"", Code::EmptyName}, Case{"A/B", Code::InvalidPathName},
          Case{"PostProcess", Code::InvalidPathName}, Case{"postprocess", Code::InvalidPathName}}) {
        CallDocument scene(env);
        const Guid call = scene.ShowCall({}, {}, CalledGraphId, each.name);
        CHECK(scene.FailsOnlyWith(each.code, call));
    }

    {
        CallDocument scene(env);
        const Guid first = scene.Add(AnimationCallGraphNodeKey, CallOf(env, CalledGraphId));
        const Guid second = scene.Add(AnimationCallGraphNodeKey, CallOf(env, CalledGraphId));
        const Guid blend = scene.Add(AnimationTwoWayBlendNodeKey);
        scene.Connect(first, CallOutputPin, blend, "A");
        scene.Connect(second, CallOutputPin, blend, "B");
        scene.Show(blend);
        CHECK(!scene.Compile());
        REQUIRE(scene.diagnostics.items.Size() == 1);
        CHECK(scene.diagnostics.items[0].code == static_cast<uint32>(Code::DuplicateCall));
    }

    {
        // 경로에 쓰는 상태 기계와 파라미터의 이름도 같은 규칙이다.
        CallDocument scene(env);
        const auto machine = scene.AddMachine("Up/Down");
        scene.Enter(machine, scene.AddState(machine.graph, "Idle").node);
        scene.Show(machine.node);
        CHECK(scene.FailsOnlyWith(Code::InvalidPathName, machine.node));
    }

    CallDocument scene(env);
    scene.AddParameter("A/B", AnimationValueType::Float);
    scene.AddReferenceOutput();
    CHECK(scene.FailsAt(Code::InvalidPathName, Guid{}, "A/B"));
}

TEST(AnimationCallDiagnostics_Pins) {
    ToolsEnv env;
    REQUIRE(env.ready);
    {
        CallDocument scene(env);
        scene.Takes("Base");
        const Guid call = scene.ShowCall();
        CHECK(scene.FailsAt(Code::CallMissingInput, call, "Base"));
    }

    {
        CallDocument scene(env);
        const Guid call = scene.ShowCall(Base);
        CHECK(scene.FailsAt(Code::CallUnknownPin, call, "Base"));
    }

    {
        CallDocument scene(env);
        const Guid call = scene.ShowCall({}, SpeedPin);
        CHECK(scene.FailsAt(Code::CallUnknownPin, call, "Speed"));
    }

    {
        CallDocument scene(env);
        scene.TakesValue("Speed", AnimationValueType::Int);
        const Guid call = scene.ShowCall({}, SpeedPin);
        CHECK(scene.FailsAt(Code::CallTypeMismatch, call, "Speed"));
    }

    // 입력 핀은 있지만 잇지 않았다.
    CallDocument scene(env);
    scene.Takes("Base");
    const Guid call = scene.Add(AnimationCallGraphNodeKey, CallOf(env, CalledGraphId, Base));
    scene.Connect(call, CallOutputPin, scene.Add(AnimationOutputNodeKey), "Result");
    CHECK(scene.FailsAt(Code::MissingPoseInput, call, "Base"));
}

TEST(AnimationCallDiagnostics_CalledGraph) {
    ToolsEnv env;
    REQUIRE(env.ready);
    {
        CallDocument scene(env);
        const Guid call = scene.ShowCall({}, {}, Guid{});
        CHECK(scene.FailsOnlyWith(Code::UnresolvedAsset, call));
    }

    {
        CallDocument scene(env, false);
        const Guid call = scene.ShowCall();
        CHECK(scene.FailsOnlyWith(Code::CallSkeletonMismatch, call));
    }

    {
        CallDocument scene(env);
        scene.signature.recursive = true;
        const Guid call = scene.ShowCall();
        CHECK(scene.FailsOnlyWith(Code::RecursiveGraph, call));
    }

    for (const uint32 depth : {AnimationMaxCallDepth - 1, AnimationMaxCallDepth}) {
        CallDocument scene(env);
        scene.signature.callDepth = depth;
        const Guid call = scene.ShowCall();
        CHECK(depth < AnimationMaxCallDepth ? scene.IsQuiet()
                                            : scene.FailsOnlyWith(Code::CallTooDeep, call));
    }

    // 자기 단위 하나를 더해 상한과 견준다.
    for (const uint32 units : {AnimationMaxGraphUnits - 1, AnimationMaxGraphUnits}) {
        CallDocument scene(env);
        scene.signature.unitCount = units;
        (void)scene.ShowCall();
        CHECK(units < AnimationMaxGraphUnits ? scene.IsQuiet()
                                             : scene.FailsOnlyWith(Code::TooManyCalls));
    }

    // 도구가 서명을 주지 않은 것은 문서의 문제가 아니다.
    CallDocument scene(env);
    scene.assets[0].signature = nullptr;
    (void)scene.ShowCall();
    const auto compiled = scene.Compile();
    CHECK(!compiled && compiled.Error() == ErrorCode::InvalidArgument);
    CHECK(scene.diagnostics.items.IsEmpty() && scene.program.IsEmpty());
}

// 결과에 이어지지 않은 노드의 에셋도 재생할 때 함께 읽는다.
TEST(AnimationCallDiagnostics_UnusedNodes) {
    ToolsEnv env;
    REQUIRE(env.ready);
    const auto leaveOut = [](CallDocument& scene) noexcept {
        (void)scene.Add(AnimationCallGraphNodeKey, CallOf(scene.env, CalledGraphId));
        scene.AddReferenceOutput();
    };
    {
        CallDocument scene(env);
        leaveOut(scene);
        CHECK(scene.IsQuiet());
    }

    {
        CallDocument scene(env, false);
        leaveOut(scene);
        CHECK(scene.FailsOnlyWith(Code::CallSkeletonMismatch));
    }

    {
        CallDocument scene(env);
        scene.signature.recursive = true;
        leaveOut(scene);
        CHECK(scene.FailsOnlyWith(Code::RecursiveGraph));
    }

    {
        CallDocument scene(env);
        scene.signature.callDepth = AnimationMaxCallDepth;
        leaveOut(scene);
        CHECK(scene.FailsOnlyWith(Code::CallTooDeep));
    }

    {
        // 이어진 노드도 쓰면 그 노드에서 한 번만 알린다.
        CallDocument scene(env);
        scene.signature.recursive = true;
        const Guid call = scene.ShowCall();
        (void)scene.Add(AnimationCallGraphNodeKey, CallOf(env, CalledGraphId, {}, {}, "Unused"));
        CHECK(scene.FailsOnlyWith(Code::RecursiveGraph, call));
    }

    GraphScene scene(env);
    const Guid clip{1, 1};
    scene.AddAsset(AnimationReferenceKind::Clip, clip, AnimationPoseSpace::Pose, 0, false);
    (void)scene.Add(AnimationClipNodeKey, env.ClipAsset(clip));
    scene.AddReferenceOutput();
    CHECK(scene.FailsOnlyWith(Code::SkeletonMismatch));
}

// 접은 그래프의 입력 pose도 주 그래프의 것과 이름을 나눠 쓰고, 전이 그래프도 그래프를 부른다.
TEST(AnimationCallDiagnostics_InnerGraphs) {
    ToolsEnv env;
    REQUIRE(env.ready);
    {
        GraphScene scene(env);
        (void)ShowInput(scene, "Base");
        const Guid collapsed = scene.Add(nodegraph::CollapsedNodeTypeName);
        (void)scene.AddCollapsed(collapsed, InnerGraphId, "In", "Out");
        const Guid second =
            scene.AddTo(InnerGraphId, AnimationInputPoseNodeKey, InputPoseName(env, "Base"));
        CHECK(scene.FailsOnlyWith(Code::DuplicateInputPose, second, InnerGraphId));
    }

    CallDocument scene(env);
    scene.Takes("Base");
    const auto machine = scene.AddMachine("Main");
    const auto idle = scene.AddState(machine.graph, "Idle");
    const auto run = scene.AddState(machine.graph, "Run");
    const auto go = scene.Go(machine.graph, idle.node, run.node, BlendsWithGraph());
    const auto graph = scene.AddEmptyTransitionGraph(go.node);
    const Guid call =
        scene.AddTo(graph.graph, AnimationCallGraphNodeKey, CallOf(env, CalledGraphId, Base));
    scene.ConnectIn(
        graph.graph,
        scene.AddTo(graph.graph, AnimationTransitionSourceNodeKey, scene.NoProperties()), "Pose",
        call, "Base");
    scene.ConnectIn(graph.graph, call, CallOutputPin, graph.result, "Result");
    scene.Enter(machine, idle.node);
    scene.Show(machine.node);
    CHECK(scene.IsQuiet());
}

// 불린 그래프의 재생은 컴파일이 볼 수 없으므로 있다고 본다.
TEST(AnimationCallDiagnostics_AutomaticTransitions) {
    ToolsEnv env;
    REQUIRE(env.ready);
    AnimationStateTransitionProperties automatic;
    automatic.automatic = true;
    CallDocument scene(env);
    const auto machine = scene.AddMachine("Main");
    const auto called = scene.AddEmptyState(machine.graph, "Called");
    scene.ConnectIn(
        called.graph,
        scene.AddTo(called.graph, AnimationCallGraphNodeKey, CallOf(env, CalledGraphId)),
        CallOutputPin, called.result, "Result");
    const auto idle = scene.AddState(machine.graph, "Idle");
    (void)scene.Go(machine.graph, called.node, idle.node, automatic, TestCondition::None);
    scene.Enter(machine, called.node);
    scene.Show(machine.node);
    CHECK(scene.IsQuiet());
}

// 그룹은 부르는 그래프와 나눠 쓴다. 그래서 다른 그래프와 이어지면 모르는 이름을 알리지 않는다.
TEST(AnimationCallDiagnostics_SyncGroups) {
    ToolsEnv env;
    REQUIRE(env.ready);
    AnimationSyncMarkerProperties marker;
    marker.syncGroup = env.N("Feet");
    marker.marker = env.N("Left");
    enum class Other : uint8 {
        None,
        Calls,
        TakesInput
    };

    for (const Other other : {Other::None, Other::Calls, Other::TakesInput}) {
        CallDocument scene(env);
        const Guid found = scene.Add(AnimationSyncMarkerPassedNodeKey, env.Save(marker));
        const Guid pick = scene.Add(AnimationSelectByBoolNodeKey);
        scene.Connect(found, "Result", pick, "Condition");
        const Guid shown = other == Other::Calls
                               ? scene.Add(AnimationCallGraphNodeKey, CallOf(env, CalledGraphId))
                           : other == Other::TakesInput
                               ? scene.Add(AnimationInputPoseNodeKey, InputPoseName(env, "Base"))
                               : scene.Add(AnimationReferencePoseNodeKey);
        scene.Connect(shown, other == Other::Calls ? CallOutputPin : StringView("Pose"), pick,
                      "True");
        scene.Connect(scene.Add(AnimationReferencePoseNodeKey), "Pose", pick, "False");
        scene.Show(pick);
        if (other == Other::None) {
            CHECK(scene.Compile());
            CHECK(scene.HasOnly(Code::UnknownSyncGroup, found, MainGraphId,
                                nodegraph::GraphDiagnosticSeverity::Warning));
        } else {
            CHECK(scene.IsQuiet());
        }
    }
}

// 입력 pose는 부르는 쪽이 주므로 상태 안에는 둘 수 없다.
TEST(AnimationCallDiagnostics_InputPosePlacement) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CallDocument scene(env);
    const auto machine = scene.AddMachine("Main");
    const auto state = scene.AddEmptyState(machine.graph, "Idle");
    const Guid input =
        scene.AddTo(state.graph, AnimationInputPoseNodeKey, InputPoseName(env, "Base"));
    scene.ConnectIn(state.graph, input, "Pose", state.result, "Result");
    scene.Enter(machine, state.node);
    scene.Show(machine.node);
    CHECK(scene.FailsOnlyWith(Code::NodeNotAllowed, input, state.graph));
}

} // namespace animation_call_diagnostic_tests
