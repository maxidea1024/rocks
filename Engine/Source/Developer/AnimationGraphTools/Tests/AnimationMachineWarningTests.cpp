#include "AnimationMachineDocumentScene.h"

#include <AnimationGraph/Nodes/AnimationTwoWayBlendProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationTwoWayBlendProperties.h>
#include <Base/InitializerList.h>

// 상태 기계의 경고마다 그 경고만 나오는 문서와, 비슷하지만 알리지 않아야 하는 문서다
// (Docs/Design/AnimationGraph 16.5절).
namespace animation_machine_warning_tests {

using namespace animation_graph_tools_test;

// 컴파일은 되고 경고가 code 하나뿐인지다. 노드는 모두 상태 기계 그래프에 있다.
bool WarnsOnlyWith(TwoStateDocument& scene, Code code, Guid node) noexcept {
    return scene.Compile().IsOk() && !scene.program.IsEmpty() &&
           scene.HasOnly(code, node, scene.machine.graph,
                         nodegraph::GraphDiagnosticSeverity::Warning);
}

bool IsQuiet(MachineDocument& scene) noexcept {
    return scene.Compile().IsOk() && scene.diagnostics.items.IsEmpty();
}

AnimationStateTransitionProperties WarningPriority(int32 priority) noexcept {
    AnimationStateTransitionProperties properties;
    properties.priority = priority;
    return properties;
}

AnimationStateTransitionProperties AutomaticTransition() noexcept {
    AnimationStateTransitionProperties properties;
    properties.automatic = true;
    return properties;
}

TEST(AnimationMachineWarnings_UnreachableState) {
    ToolsEnv env;
    REQUIRE(env.ready);
    TwoStateDocument scene(env);
    const Guid graph = scene.machine.graph;
    const auto lost = scene.AddState(graph, "Lost");
    CHECK(WarnsOnlyWith(scene, Code::UnreachableState, lost.node));
    // 끈 전이와 거기서 나가는 전이로는 닿지 않는다.
    AnimationStateTransitionProperties off;
    off.disabled = true;
    (void)scene.Go(graph, scene.idle.node, lost.node, off);
    (void)scene.Go(graph, lost.node, scene.run.node);
    CHECK(WarnsOnlyWith(scene, Code::UnreachableState, lost.node));
    // 조건은 보지 않는다. 늘 거짓이어도 닿는 것으로 친다.
    (void)scene.Go(graph, scene.idle.node, lost.node);
    CHECK(IsQuiet(scene));
}

TEST(AnimationMachineWarnings_BlockedTransition) {
    ToolsEnv env;
    REQUIRE(env.ready);
    const auto blocks = [&](const AnimationStateTransitionProperties& first) noexcept {
        TwoStateDocument scene(env, first, TestCondition::AlwaysTrue);
        const Guid graph = scene.machine.graph;
        const auto jump = scene.AddState(graph, "Jump");
        const auto behind = scene.Go(graph, scene.idle.node, jump.node, WarningPriority(2));
        const bool warned = WarnsOnlyWith(scene, Code::BlockedTransition, behind.node);
        CHECK(warned || scene.diagnostics.items.IsEmpty());
        return warned;
    };
    CHECK(blocks({}));
    CHECK(!blocks(WarningPriority(3)));
    AnimationStateTransitionProperties active;
    active.onlyWhenActive = true;
    CHECK(!blocks(active));
    AnimationStateTransitionProperties reentry;
    reentry.minTimeBeforeReentry = 0.0f;
    CHECK(!blocks(reentry));
    {
        // 분기점의 뒤가 막히면 다음 전이를 본다.
        TwoStateDocument scene(env, WarningPriority(2));
        const Guid graph = scene.machine.graph;
        const auto split = scene.AddJunction(graph, "Split");
        (void)scene.Go(graph, scene.idle.node, split.node, {}, TestCondition::AlwaysTrue);
        (void)scene.Go(graph, split.node, scene.run.node);
        CHECK(IsQuiet(scene));
    }

    {
        // 자기 자신으로 가는 전이는 allowSelf에 따라 쉰다.
        TwoStateDocument scene(env, WarningPriority(2));
        (void)scene.Go(scene.machine.graph, scene.idle.node, scene.idle.node, {},
                       TestCondition::AlwaysTrue);
        CHECK(IsQuiet(scene));
    }

    // 별칭에서 나가는 전이는 한 상태에서라도 고를 수 있으면 알리지 않는다.
    TwoStateDocument scene(env, {}, TestCondition::AlwaysTrue);
    const Guid graph = scene.machine.graph;
    const Guid both[] = {scene.idle.node, scene.run.node};
    (void)scene.Go(graph, scene.AddAlias(graph, both), scene.idle.node, WarningPriority(2));
    CHECK(IsQuiet(scene));
}

TEST(AnimationMachineWarnings_ConditionNotConnected) {
    ToolsEnv env;
    REQUIRE(env.ready);
    AnimationGraphValue value;
    value.boolValue = true;
    {
        TwoStateDocument scene(env, {}, TestCondition::None);
        CHECK(WarnsOnlyWith(scene, Code::ConditionNotConnected, scene.go.node));
        // 핀에 참을 적었으면 뜻이 분명하다.
        scene.SetPin(scene.go.result, "Result", env.Save(value));
        CHECK(IsQuiet(scene));
    }

    TwoStateDocument scene(env);
    const Guid graph = scene.machine.graph;
    const auto split = scene.AddJunction(graph, "Split", TestCondition::None);
    (void)scene.Go(graph, scene.idle.node, split.node);
    (void)scene.Go(graph, split.node, scene.run.node);
    CHECK(WarnsOnlyWith(scene, Code::ConditionNotConnected, split.node));
}

TEST(AnimationMachineWarnings_AutomaticWithoutPlayer) {
    ToolsEnv env;
    REQUIRE(env.ready);
    const Guid clip{1, 1};
    {
        TwoStateDocument scene(env, AutomaticTransition(), TestCondition::None);
        CHECK(WarnsOnlyWith(scene, Code::AutomaticWithoutPlayer, scene.go.node));
    }

    for (const bool ignored : {false, true}) {
        TwoStateDocument scene(env);
        scene.AddAsset(AnimationReferenceKind::Clip, clip);
        AnimationClipNodeProperties properties;
        properties.clip = {clip};
        properties.ignoreForAutomatic = ignored;
        const auto play = scene.AddEmptyState(scene.machine.graph, "Play");
        scene.ConnectIn(play.graph,
                        scene.AddTo(play.graph, AnimationClipNodeKey, env.Save(properties)), "Pose",
                        play.result, "Result");
        (void)scene.Go(scene.machine.graph, scene.run.node, play.node);
        const auto leave = scene.Go(scene.machine.graph, play.node, scene.idle.node,
                                    AutomaticTransition(), TestCondition::None);
        CHECK(ignored ? WarnsOnlyWith(scene, Code::AutomaticWithoutPlayer, leave.node)
                      : IsQuiet(scene));
    }

    // 바깥에 저장한 자세는 읽는 노드가 모두 그 상태 안에 있을 때만 그 상태의 재생이다.
    for (const bool shared : {false, true}) {
        TwoStateDocument scene(env);
        const Guid graph = scene.machine.graph;
        scene.AddAsset(AnimationReferenceKind::Clip, clip);
        const Guid save = scene.Add(AnimationSavePoseNodeKey, env.SavedPoseName("Base"));
        scene.Connect(scene.Add(AnimationClipNodeKey, env.ClipAsset(clip)), "Pose", save, "Pose");
        const auto read = [&](StringView name) noexcept {
            const auto state = scene.AddEmptyState(graph, name);
            const Guid use =
                scene.AddTo(state.graph, AnimationUsePoseNodeKey, env.SavedPoseName("Base"));
            scene.ConnectIn(state.graph, use, "Pose", state.result, "Result");
            (void)scene.Go(graph, scene.idle.node, state.node);
            return state.node;
        };
        const Guid first = read("First");
        if (shared) {
            (void)read("Second");
        }

        const auto leave =
            scene.Go(graph, first, scene.idle.node, AutomaticTransition(), TestCondition::None);
        CHECK(shared ? WarnsOnlyWith(scene, Code::AutomaticWithoutPlayer, leave.node)
                     : IsQuiet(scene));
    }
}

TEST(AnimationMachineWarnings_AliasIncomplete) {
    ToolsEnv env;
    REQUIRE(env.ready);
    {
        // 빈 별칭에서 나가는 자동 전이는 별칭만 알린다.
        TwoStateDocument scene(env);
        const Guid graph = scene.machine.graph;
        const Guid alias = scene.AddAlias(graph, {});
        (void)scene.Go(graph, alias, scene.run.node, AutomaticTransition(), TestCondition::None);
        CHECK(WarnsOnlyWith(scene, Code::AliasIncomplete, alias));
    }

    // 문서에 없는 것, 상태가 아닌 것, 다른 상태 기계의 상태다.
    for (uint32 index = 0; index < 3; ++index) {
        TwoStateDocument scene(env);
        const Guid graph = scene.machine.graph;
        const auto outer = scene.AddEmptyState(graph, "Outer");
        (void)scene.Go(graph, scene.idle.node, outer.node);
        const auto inner = scene.AddMachine("Inner", outer.graph);
        const auto walk = scene.AddState(inner.graph, "Walk");
        scene.Enter(inner, walk.node);
        scene.ConnectIn(outer.graph, inner.node, "Pose", outer.result, "Result");
        const Guid strangers[] = {Guid{9, 9}, scene.go.node, walk.node};
        const Guid states[] = {scene.idle.node, strangers[index]};
        const Guid alias = scene.AddAlias(graph, states);
        (void)scene.Go(graph, alias, scene.run.node);
        CHECK(WarnsOnlyWith(scene, Code::AliasIncomplete, alias));
    }
}

TEST(AnimationMachineWarnings_EntryMayBlock) {
    ToolsEnv env;
    REQUIRE(env.ready);
    const auto blocks = [&](TestCondition second, TestCondition last,
                            const AnimationStateTransitionProperties& properties) noexcept {
        TwoStateDocument scene(env);
        const Guid graph = scene.machine.graph;
        const auto start = scene.AddJunction(graph, "Start");
        const auto split = scene.AddJunction(graph, "Split", second);
        (void)scene.Go(graph, start.node, split.node, {}, TestCondition::AlwaysTrue);
        (void)scene.Go(graph, split.node, scene.idle.node, properties, last);
        // 입구를 분기점으로 옮긴다.
        for (nodegraph::GraphEdge& edge : scene.Find(graph).edges) {
            edge.toNode = edge.fromNode == scene.machine.result ? start.node : edge.toNode;
        }

        const bool warned = WarnsOnlyWith(scene, Code::EntryMayBlock, start.node);
        CHECK(warned || scene.diagnostics.items.IsEmpty());
        return warned;
    };
    CHECK(!blocks(TestCondition::AlwaysTrue, TestCondition::AlwaysTrue, {}));
    CHECK(blocks(TestCondition::AlwaysTrue, TestCondition::AlwaysFalse, {}));
    CHECK(blocks(TestCondition::AlwaysFalse, TestCondition::AlwaysTrue, {}));
    AnimationStateTransitionProperties guarded;
    guarded.onlyWhenActive = true;
    CHECK(blocks(TestCondition::AlwaysTrue, TestCondition::AlwaysTrue, guarded));
}

// 상태마다 같은 슬롯을 두는 것은 흔하다. 한 그래프 안에서만 알린다.
TEST(AnimationMachineWarnings_SlotsInDifferentStates) {
    ToolsEnv env;
    REQUIRE(env.ready);
    TwoStateDocument scene(env);
    const Guid graph = scene.machine.graph;
    const auto addSlot = [&](Guid state) noexcept {
        const Guid slot = scene.AddTo(state, AnimationSlotNodeKey, env.SlotName("Body"));
        scene.ConnectIn(state,
                        scene.AddTo(state, AnimationReferencePoseNodeKey, scene.NoProperties()),
                        "Pose", slot, "Source");
        return slot;
    };
    for (const StringView name : {StringView("First"), StringView("Second")}) {
        const auto state = scene.AddEmptyState(graph, name);
        scene.ConnectIn(state.graph, addSlot(state.graph), "Pose", state.result, "Result");
        (void)scene.Go(graph, scene.idle.node, state.node);
    }

    CHECK(IsQuiet(scene));

    // 앞의 상태에 같은 이름이 있어도 한 상태 안의 둘은 알린다.
    const auto state = scene.AddEmptyState(graph, "Third");
    (void)scene.Go(graph, scene.idle.node, state.node);
    const Guid first = addSlot(state.graph);
    const Guid second = addSlot(state.graph);
    const Guid blend = scene.AddTo(state.graph, AnimationTwoWayBlendNodeKey,
                                   env.Save(AnimationTwoWayBlendProperties()));
    scene.ConnectIn(state.graph, first, "Pose", blend, "A");
    scene.ConnectIn(state.graph, second, "Pose", blend, "B");
    scene.ConnectIn(state.graph, blend, "Pose", state.result, "Result");
    CHECK(scene.Compile().IsOk());
    REQUIRE(scene.diagnostics.items.Size() == 1);
    CHECK(scene.diagnostics.items[0].code == static_cast<uint32>(Code::DuplicateSlot));
    CHECK(scene.diagnostics.items[0].graph == state.graph);
}

} // namespace animation_machine_warning_tests
