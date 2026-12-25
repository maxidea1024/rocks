#include "AnimationMachineDocumentScene.h"

#include <AnimationGraph/AnimationProgramFormat.h>
#include <AnimationGraph/Nodes/AnimationStateValueProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationStateValueProperties.h>
#include <AnimationGraph/Nodes/AnimationTwoWayBlendProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationTwoWayBlendProperties.h>
#include <TestSupport/NFailAllocator.h>

// 상태 기계가 있는 문서를 프로그램의 표로 바꾸는 시험이다(Docs/Design/AnimationGraph 16.5절).
namespace animation_machine_compile_tests {

using namespace animation_graph_tools_test;

// 경고 없이 컴파일한 프로그램의 표다.
struct CompiledTables {
    explicit CompiledTables(MachineDocument& scene) noexcept : tables(scene.env.Memory()) {
        ready =
            scene.Compile().IsOk() && scene.diagnostics.items.IsEmpty() &&
            ReadAnimationProgramTables(scene.program.View(), scene.env.assets.names, tables).IsOk();
    }

    StringView KeyOf(uint32 nodeType) const noexcept {
        return tables.nodeTypes[nodeType].key;
    }

    // 상태에서 나가는 전이의 번호다.
    Span<const uint32> Outgoing(uint32 state) const noexcept {
        const AnimationProgramRange range = tables.states[state].outgoing;
        return tables.outgoing.View().Slice(range.first, range.count);
    }

    // 상수 조건의 값이다.
    bool Constant(const AnimationProgramCondition& condition) const noexcept {
        CHECK(condition.value.Table() == AnimationValueTable::Constant);
        CHECK(condition.required.count == 0);
        return condition.value.Table() == AnimationValueTable::Constant &&
               tables.constants[condition.value.Index()].value.boolValue;
    }

    AnimationProgramTables tables;
    bool ready = false;
};

AnimationStateTransitionProperties WithPriority(int32 priority) noexcept {
    AnimationStateTransitionProperties properties;
    properties.priority = priority;
    return properties;
}

TEST(AnimationMachineCompile_StatesAndTransitions) {
    ToolsEnv env;
    REQUIRE(env.ready);
    TwoStateDocument scene(env, {}, TestCondition::AlwaysTrue);
    const CompiledTables compiled(scene);
    REQUIRE(compiled.ready);
    const AnimationProgramTables& tables = compiled.tables;
    // Output, 상태 기계, 두 상태의 기준 자세다. 상태의 Output은 표에 없다.
    REQUIRE(tables.poses.Size() == 4 && tables.machines.Size() == 1);
    const AnimationProgramMachine& machine = tables.machines[0];
    CHECK(machine.pose == 1 && machine.entry == 0);
    CHECK(compiled.KeyOf(tables.poses[1].nodeType) == AnimationStateMachineNodeKey);
    CHECK(tables.poses[1].poses.count == 2 && tables.poses[1].inputs.count == 0);
    REQUIRE(machine.states.count == 2 && machine.transitions.count == 1);
    CHECK(compiled.KeyOf(tables.states[0].nodeType) == AnimationStateNodeKey);
    CHECK(!compiled.Constant(tables.states[0].condition));
    REQUIRE(compiled.Outgoing(0).Size() == 1);
    CHECK(compiled.Outgoing(0)[0] == 0 && compiled.Outgoing(1).IsEmpty());
    CHECK(tables.transitions[0].target == 1);
    CHECK(compiled.Constant(tables.transitions[0].condition));
    CHECK(scene.Load());
}

TEST(AnimationMachineCompile_ConditionReadsItsCommands) {
    ToolsEnv env;
    REQUIRE(env.ready);
    TwoStateDocument scene(env, {}, TestCondition::None);
    scene.AddParameter("Speed", AnimationValueType::Float);
    // 조건의 계산 일부가 접힌 그래프 안에 있다.
    const Guid collapsed =
        scene.AddTo(scene.go.graph, nodegraph::CollapsedNodeTypeName, scene.NoProperties());
    const GraphScene::Collapsed inner =
        scene.AddCollapsed(collapsed, InnerGraphId, "Amount", "Total");
    const Guid twice = scene.AddTo(InnerGraphId, "Animation.Multiply.Float", scene.NoProperties());
    scene.ConnectIn(InnerGraphId, inner.entry, "Amount", twice, "A");
    scene.ConnectIn(InnerGraphId, twice, "Result", inner.exit, "Total");
    scene.SetPin(twice, "B", env.FloatValue(2.0f));
    const Guid speed =
        scene.AddTo(scene.go.graph, "Animation.Parameter.Float", env.ParameterName("Speed"));
    const Guid greater =
        scene.AddTo(scene.go.graph, "Animation.Greater.Float", scene.NoProperties());
    scene.ConnectIn(scene.go.graph, speed, "Value", collapsed, "Amount");
    scene.ConnectIn(scene.go.graph, collapsed, "Total", greater, "A");
    scene.ConnectIn(scene.go.graph, greater, "Result", scene.go.result, "Result");

    const CompiledTables compiled(scene);
    REQUIRE(compiled.ready);
    const AnimationProgramTables& tables = compiled.tables;
    REQUIRE(tables.commands.Size() == 2);
    const AnimationProgramCondition& condition = tables.transitions[0].condition;
    CHECK(condition.value.Table() == AnimationValueTable::Result);
    REQUIRE(condition.required.count == 2);
    const uint32 first = tables.requiredCommands[condition.required.first];
    const uint32 second = tables.requiredCommands[condition.required.first + 1];
    CHECK(first == 0 && second == 1);
    // 계산은 조건에만 필요하다.
    for (const AnimationProgramPose& pose : tables.poses) {
        CHECK(pose.required.count == 0);
    }
}

TEST(AnimationMachineCompile_PriorityThenId) {
    ToolsEnv env;
    REQUIRE(env.ready);
    TwoStateDocument scene(env, WithPriority(2));
    const Guid graph = scene.machine.graph;
    (void)scene.Go(graph, scene.idle.node, scene.run.node, WithPriority(1));
    (void)scene.Go(graph, scene.idle.node, scene.run.node, WithPriority(2));
    (void)scene.Go(graph, scene.idle.node, scene.run.node, WithPriority(-1));
    const CompiledTables compiled(scene);
    REQUIRE(compiled.ready);
    REQUIRE(compiled.Outgoing(0).Size() == 4);
    const uint32 expected[] = {3, 1, 0, 2};
    for (usize index = 0; index < 4; ++index) {
        CHECK(compiled.Outgoing(0)[index] == expected[index]);
    }
}

TEST(AnimationMachineCompile_AliasesShareTheTransition) {
    ToolsEnv env;
    REQUIRE(env.ready);
    TwoStateDocument scene(env, WithPriority(5));
    const Guid graph = scene.machine.graph;
    const auto jump = scene.AddState(graph, "Jump");
    // 고른 상태에서 나가는 전이다. 같은 상태를 두 번 적어도 한 번이다.
    const Guid some[] = {scene.idle.node, scene.run.node, scene.idle.node};
    (void)scene.Go(graph, scene.AddAlias(graph, some), jump.node, WithPriority(3));
    // 모든 상태에서 나가고, 상태 하나를 가리키는 별칭으로 간다.
    const Guid back = scene.AddAlias(graph, {&scene.idle.node, 1});
    (void)scene.Go(graph, scene.AddAlias(graph, {}, true), back, WithPriority(4));
    const CompiledTables compiled(scene);
    REQUIRE(compiled.ready);
    REQUIRE(compiled.tables.transitions.Size() == 3);
    CHECK(compiled.tables.transitions[1].target == 2);
    CHECK(compiled.tables.transitions[2].target == 0);
    const auto same = [&](uint32 state, Span<const uint32> expected) noexcept {
        const Span<const uint32> outgoing = compiled.Outgoing(state);
        bool equal = outgoing.Size() == expected.Size();
        for (usize index = 0; equal && index < expected.Size(); ++index) {
            equal = outgoing[index] == expected[index];
        }

        return equal;
    };
    const uint32 idle[] = {1, 2, 0};
    const uint32 run[] = {1, 2};
    const uint32 jumping[] = {2};
    CHECK(same(0, idle) && same(1, run) && same(2, jumping));
}

TEST(AnimationMachineCompile_DisabledTransitionsAreSkipped) {
    ToolsEnv env;
    REQUIRE(env.ready);
    TwoStateDocument scene(env);
    AnimationStateTransitionProperties off;
    off.disabled = true;
    // 조건이 비었고 커브도 고르지 않았지만 끈 전이는 보지 않는다.
    off.easing = BlendEasing::Custom;
    const auto skipped =
        scene.Go(scene.machine.graph, scene.run.node, scene.idle.node, off, TestCondition::None);
    // 조건 안에 이 자리에 둘 수 없는 노드가 있어도 같다.
    scene.ConnectIn(skipped.graph, scene.AddTo(skipped.graph, "Test.Missing", scene.NoProperties()),
                    "Value", skipped.result, "Result");
    const CompiledTables compiled(scene);
    REQUIRE(compiled.ready);
    CHECK(compiled.tables.transitions.Size() == 1 && compiled.Outgoing(1).IsEmpty());
}

TEST(AnimationMachineCompile_Junctions) {
    ToolsEnv env;
    REQUIRE(env.ready);
    MachineDocument scene(env);
    const auto machine = scene.AddMachine("Main");
    const auto split = scene.AddJunction(machine.graph, "Split", TestCondition::AlwaysTrue);
    const auto idle = scene.AddState(machine.graph, "Idle");
    (void)scene.Go(machine.graph, split.node, idle.node, {}, TestCondition::AlwaysTrue);
    // 모든 상태에는 분기점도 든다. 자동 전이는 분기점에서만 뺀다.
    AnimationStateTransitionProperties automatic;
    automatic.automatic = true;
    const Guid all = scene.AddAlias(machine.graph, {}, true);
    (void)scene.Go(machine.graph, all, idle.node, WithPriority(2));
    scene.AddAsset(AnimationReferenceKind::Clip, Guid{1, 1});
    const auto play = scene.AddEmptyState(machine.graph, "Play");
    scene.ConnectIn(play.graph,
                    scene.AddTo(play.graph, AnimationClipNodeKey, env.ClipAsset(Guid{1, 1})),
                    "Pose", play.result, "Result");
    (void)scene.Go(machine.graph, idle.node, play.node);
    (void)scene.Go(machine.graph, all, idle.node, automatic, TestCondition::None);
    scene.Enter(machine, split.node);
    scene.Show(machine.node);
    const CompiledTables compiled(scene);
    REQUIRE(compiled.ready);
    const AnimationProgramTables& tables = compiled.tables;
    REQUIRE(tables.states.Size() == 3 && tables.transitions.Size() == 4);
    CHECK(compiled.KeyOf(tables.states[0].nodeType) == AnimationStateJunctionNodeKey);
    CHECK(compiled.Constant(tables.states[0].condition));
    // 분기점은 자세 입력이 아니다.
    CHECK(tables.poses[tables.machines[0].pose].poses.count == 2);
    CHECK(compiled.Outgoing(0).Size() == 2);
    CHECK(compiled.Outgoing(1).Size() == 3 && compiled.Outgoing(2).Size() == 2);
    // 자동 전이의 조건은 상수 거짓이다.
    CHECK(!compiled.Constant(tables.transitions[3].condition));
}

TEST(AnimationMachineCompile_MachineInsideAState) {
    ToolsEnv env;
    REQUIRE(env.ready);
    TwoStateDocument scene(env);
    // 바깥에 저장한 자세를 안쪽 상태가 읽는다.
    const Guid save = scene.Add(AnimationSavePoseNodeKey, env.SavedPoseName("Base"));
    scene.Connect(scene.Add(AnimationReferencePoseNodeKey), "Pose", save, "Pose");
    const auto outer = scene.AddEmptyState(scene.machine.graph, "Move");
    (void)scene.Go(scene.machine.graph, scene.run.node, outer.node);
    const auto inner = scene.AddMachine("Inner", outer.graph);
    scene.ConnectIn(outer.graph, inner.node, "Pose", outer.result, "Result");
    const auto walk = scene.AddEmptyState(inner.graph, "Idle");
    scene.ConnectIn(walk.graph,
                    scene.AddTo(walk.graph, AnimationUsePoseNodeKey, env.SavedPoseName("Base")),
                    "Pose", walk.result, "Result");
    scene.Enter(inner, walk.node);
    const CompiledTables compiled(scene);
    REQUIRE(compiled.ready);
    const AnimationProgramTables& tables = compiled.tables;
    REQUIRE(tables.machines.Size() == 2);
    // 표는 자세의 번호 순이고 바깥이 앞이다.
    CHECK(tables.machines[0].pose < tables.machines[1].pose);
    CHECK(tables.machines[0].states.count == 3 && tables.machines[1].states.count == 1);
    CHECK(tables.machines[1].states.first == 3);
    // 저장한 자세는 읽는 노드 뒤에 온다.
    CHECK(compiled.KeyOf(tables.poses[tables.poses.Size() - 2].nodeType) ==
          AnimationSavePoseNodeKey);
    CHECK(scene.Load());
}

TEST(AnimationMachineCompile_StateValues) {
    ToolsEnv env;
    REQUIRE(env.ready);
    TwoStateDocument scene(env, {}, TestCondition::None);
    // 조건에서는 상태 기계와 상태를 비워 둘 수 있다.
    const Guid remaining = scene.AddTo(scene.go.graph, AnimationStateRemainingSecondsNodeKey,
                                       env.Save(AnimationStateValueProperties()));
    const Guid less = scene.AddTo(scene.go.graph, "Animation.Less.Float", scene.NoProperties());
    scene.ConnectIn(scene.go.graph, remaining, "Result", less, "A");
    scene.ConnectIn(scene.go.graph, less, "Result", scene.go.result, "Result");
    // 밖에서는 이름을 적는다.
    AnimationStateValueProperties named;
    named.machine = env.N("Main");
    named.state = env.N("Run");
    const auto shown = scene.AddEmptyState(scene.machine.graph, "Shown");
    (void)scene.Go(scene.machine.graph, scene.run.node, shown.node);
    const Guid blend = scene.AddTo(shown.graph, AnimationTwoWayBlendNodeKey,
                                   env.Save(AnimationTwoWayBlendProperties()));
    scene.ConnectIn(shown.graph,
                    scene.AddTo(shown.graph, AnimationStateWeightNodeKey, env.Save(named)),
                    "Result", blend, "Weight");
    for (const StringView pin : {StringView("A"), StringView("B")}) {
        const Guid pose =
            scene.AddTo(shown.graph, AnimationReferencePoseNodeKey, scene.NoProperties());
        scene.ConnectIn(shown.graph, pose, "Pose", blend, pin);
    }

    scene.ConnectIn(shown.graph, blend, "Pose", shown.result, "Result");
    const CompiledTables compiled(scene);
    REQUIRE(compiled.ready);
    // 조건의 둘과 자세의 하나다.
    CHECK(compiled.tables.commands.Size() == 3);
}

TEST(AnimationMachineCompile_SameDocumentSameBytes) {
    ToolsEnv env;
    REQUIRE(env.ready);
    TwoStateDocument scene(env);
    REQUIRE(scene.Compile());
    Array<uint8> first(env.Memory());
    REQUIRE(first.TryAppend(scene.program.View()));
    // 정규 순서로 돌아가므로 배열을 섞어도 같다.
    for (nodegraph::Graph& graph : scene.document.graphs) {
        const usize count = graph.nodes.Size();
        for (usize index = 0; index < count / 2; ++index) {
            nodegraph::GraphNode moved = Move(graph.nodes[index]);
            graph.nodes[index] = Move(graph.nodes[count - 1 - index]);
            graph.nodes[count - 1 - index] = Move(moved);
        }
    }

    REQUIRE(scene.Compile());
    CHECK(asset_test::SameBytes(first.View(), scene.program.View()));
}

// 기능을 두루 쓰는 문서다.
void BuildFullMachine(TwoStateDocument& scene) noexcept {
    ToolsEnv& env = scene.env;
    const Guid graph = scene.machine.graph;
    scene.AddParameter("Fast", AnimationValueType::Bool);
    const auto split = scene.AddJunction(graph, "Split");
    const auto jump = scene.AddState(graph, "Jump");
    const auto turn = scene.Go(graph, scene.run.node, split.node, {}, TestCondition::None);
    const Guid fast =
        scene.AddTo(turn.graph, "Animation.Parameter.Bool", env.ParameterName("Fast"));
    const Guid slow = scene.AddTo(turn.graph, "Animation.Not", scene.NoProperties());
    scene.ConnectIn(turn.graph, fast, "Value", slow, "Value");
    scene.ConnectIn(turn.graph, slow, "Result", turn.result, "Result");
    (void)scene.Go(graph, split.node, jump.node);
    const Guid landed[] = {jump.node, scene.run.node};
    (void)scene.Go(graph, scene.AddAlias(graph, landed), scene.idle.node);
    AnimationStateTransitionProperties automatic;
    automatic.automatic = true;
    (void)scene.Go(graph, jump.node, scene.idle.node, automatic, TestCondition::None);
}

TEST(AnimationMachineCompile_EveryAllocationFailureIsReported) {
    ToolsEnv env;
    REQUIRE(env.ready);
    TwoStateDocument scene(env);
    BuildFullMachine(scene);
    REQUIRE(scene.Compile());
    const AnimationGraphCompileInput input{scene.document,
                                           scene.parameters.View(),
                                           scene.assets.View(),
                                           env.documentNodes.Registry(),
                                           env.documentNodes.Catalog(),
                                           GraphAssetId};
    test::NFailAllocator failing(env.Memory());
    uint64 attempts = 0;
    {
        nodegraph::GraphDiagnosticList diagnostics(failing);
        Array<uint8> program(failing);
        failing.DisableFailure();
        REQUIRE(CompileAnimationGraph(input, failing, diagnostics, program));
        attempts = failing.Attempts();
    }

    REQUIRE(attempts > 0);
    for (uint64 attempt = 1; attempt <= attempts; ++attempt) {
        nodegraph::GraphDiagnosticList diagnostics(failing);
        Array<uint8> program(failing);
        failing.FailOnAttempt(attempt);
        const auto compiled = CompileAnimationGraph(input, failing, diagnostics, program);
        CHECK(!compiled && compiled.Error() == ErrorCode::OutOfMemory && program.IsEmpty());
    }
}

} // namespace animation_machine_compile_tests
