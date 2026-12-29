#include "AnimationMachineDocumentScene.h"

#include <AnimationGraph/Nodes/AnimationClipNodeProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationClipNodeProperties.h>
#include <AnimationGraph/Nodes/AnimationSavedPoseProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSavedPoseProperties.h>
#include <AnimationGraph/Nodes/AnimationStateAliasProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationStateAliasProperties.h>
#include <AnimationGraph/Nodes/AnimationSyncNodeProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSyncNodeProperties.h>
#include <AnimationGraph/Nodes/AnimationTransitionRequestedProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationTransitionRequestedProperties.h>
#include <AnimationGraphTools/AnimationGraphNames.h>

// 속성이 가리키는 이름을 모으는 시험이다(Docs/Design/AnimationGraph 24.8.3절).
namespace animation_graph_names_tests {

using namespace animation_graph_tools_test;

template <class... Names>
bool IsList(const Array<String>& names, Names... expected) noexcept {
    const StringView list[] = {expected...};
    bool isSame = names.Size() == sizeof...(Names);
    for (usize index = 0; isSame && index < sizeof...(Names); ++index) {
        isSame = names[index].View() == list[index];
    }

    return isSame;
}

struct NamesScene {
    explicit NamesScene(ToolsEnv& environment) noexcept
        : env(environment), scene(environment), names(environment.Memory()) {
    }

    bool Collect(AnimationGraphNameKind kind) noexcept {
        return static_cast<bool>(CollectAnimationGraphNames(
            scene.document, env.documentNodes.Catalog(), kind, env.Memory(), names));
    }

    // graph의 노드가 machine의 상태를 고를 때의 목록이다.
    bool CollectStates(Guid graph, StringView machine) noexcept {
        return static_cast<bool>(
            CollectAnimationStateNames(scene.document, env.documentNodes.Catalog(), {graph, Guid{}},
                                       machine, env.Memory(), names));
    }

    Guid AddSavedPose(Guid graph, StringView type, StringView name) noexcept {
        AnimationSavedPoseProperties properties;
        properties.name = env.N(name);
        return scene.AddTo(graph, type, env.Save(properties));
    }

    ToolsEnv& env;
    TwoStateDocument scene;
    Array<String> names;
};

// 하위 그래프의 것도 들고, 읽는 노드의 이름은 들지 않는다. 겹치는 이름은 하나다.
TEST(AnimationGraphNames_SavedPoses) {
    ToolsEnv env;
    REQUIRE(env.ready);
    NamesScene bench(env);
    REQUIRE(bench.Collect(AnimationGraphNameKind::SavedPose));
    CHECK(bench.names.IsEmpty());
    (void)bench.AddSavedPose(MainGraphId, AnimationSavePoseNodeKey, "Upper");
    (void)bench.AddSavedPose(bench.scene.idle.graph, AnimationSavePoseNodeKey, "Base");
    (void)bench.AddSavedPose(MainGraphId, AnimationSavePoseNodeKey, "UPPER");
    (void)bench.AddSavedPose(MainGraphId, AnimationSavePoseNodeKey, "");
    (void)bench.AddSavedPose(MainGraphId, AnimationUsePoseNodeKey, "Missing");
    REQUIRE(bench.Collect(AnimationGraphNameKind::SavedPose));
    REQUIRE(bench.names.Size() == 2);
    CHECK(bench.names[0].View() == "Base");
    CHECK(NameTextEquals(bench.names[1].View(), "Upper"));
}

TEST(AnimationGraphNames_StateMachines) {
    ToolsEnv env;
    REQUIRE(env.ready);
    NamesScene bench(env);
    (void)bench.scene.AddMachine("Inner", bench.scene.idle.graph);
    REQUIRE(bench.Collect(AnimationGraphNameKind::StateMachine));
    CHECK(IsList(bench.names, "Inner", "Main"));
}

// 재생하는 노드의 그룹과 전이가 요구하는 그룹이다.
TEST(AnimationGraphNames_SyncGroups) {
    ToolsEnv env;
    REQUIRE(env.ready);
    NamesScene bench(env);
    AnimationClipNodeProperties clip;
    clip.syncGroup = env.N("Walk");
    (void)bench.scene.AddTo(bench.scene.idle.graph, AnimationClipNodeKey, env.Save(clip));
    AnimationSyncNodeProperties sync;
    sync.syncGroup = env.N("Legs");
    (void)bench.scene.AddTo(MainGraphId, AnimationSyncNodeKey, env.Save(sync));
    AnimationStateTransitionProperties transition;
    transition.requiredSyncGroup = env.N("Aim");
    (void)bench.scene.Go(bench.scene.machine.graph, bench.scene.run.node, bench.scene.idle.node,
                         transition, TestCondition::AlwaysFalse);
    REQUIRE(bench.Collect(AnimationGraphNameKind::SyncGroup));
    CHECK(IsList(bench.names, "Aim", "Legs", "Walk"));
}

// 전이 요청을 읽는 노드의 이름이다. 어느 그래프에 있든 모은다.
TEST(AnimationGraphNames_TransitionRequests) {
    ToolsEnv env;
    REQUIRE(env.ready);
    NamesScene bench(env);
    const auto add = [&](Guid graph, StringView name) noexcept {
        AnimationTransitionRequestedProperties properties;
        properties.name = env.N(name);
        (void)bench.scene.AddTo(graph, AnimationTransitionRequestedNodeKey, env.Save(properties));
    };
    add(bench.scene.go.graph, "Land");
    add(bench.scene.go.graph, "Jump");
    add(bench.scene.idle.graph, "jump");
    REQUIRE(bench.Collect(AnimationGraphNameKind::TransitionRequest));
    REQUIRE(bench.names.Size() == 2);
    CHECK(NameTextEquals(bench.names[0].View(), "Jump") && bench.names[1].View() == "Land");
}

// 이름으로 고른 상태 기계의 상태만이다. 별칭은 상태가 아니다.
TEST(AnimationGraphNames_StatesOfNamedMachine) {
    ToolsEnv env;
    REQUIRE(env.ready);
    NamesScene bench(env);
    AnimationStateAliasProperties alias(env.Memory());
    alias.name = env.N("Any");
    (void)bench.scene.AddTo(bench.scene.machine.graph, AnimationStateAliasNodeKey, env.Save(alias));
    const MachineDocument::Owner inner = bench.scene.AddMachine("Inner", bench.scene.idle.graph);
    (void)bench.scene.AddState(inner.graph, "Turn");
    REQUIRE(bench.CollectStates(MainGraphId, "main"));
    CHECK(IsList(bench.names, "Idle", "Run"));
    REQUIRE(bench.CollectStates(MainGraphId, "Inner"));
    CHECK(IsList(bench.names, "Turn"));
    REQUIRE(bench.CollectStates(MainGraphId, "Other"));
    CHECK(bench.names.IsEmpty());
}

// 이름을 비우면 조건을 담은 상태 기계다. 상태 안과 상태 기계 밖에서는 비울 수 없다.
TEST(AnimationGraphNames_StatesOfEnclosingMachine) {
    ToolsEnv env;
    REQUIRE(env.ready);
    NamesScene bench(env);
    REQUIRE(bench.CollectStates(bench.scene.go.graph, ""));
    CHECK(IsList(bench.names, "Idle", "Run"));
    REQUIRE(bench.CollectStates(bench.scene.idle.graph, ""));
    CHECK(bench.names.IsEmpty());
    REQUIRE(bench.CollectStates(MainGraphId, ""));
    CHECK(bench.names.IsEmpty());

    // 주인이 서로 물려도 끝난다.
    const MachineDocument::Owner first =
        bench.scene.AddOwner(MainGraphId, nodegraph::CollapsedNodeTypeName,
                             bench.scene.NoProperties(), AnimationGraphRole::Main);
    bench.scene.Find(first.graph).ownerNode = first.result;
    REQUIRE(bench.CollectStates(first.graph, ""));
    CHECK(bench.names.IsEmpty());
}

} // namespace animation_graph_names_tests
