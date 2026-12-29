#include "AnimationMachineDocumentScene.h"

#include <AnimationGraph/Nodes/AnimationClipNodeProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationClipNodeProperties.h>
#include <AnimationGraph/Nodes/AnimationSyncBetweenProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSyncBetweenProperties.h>
#include <AnimationGraph/Nodes/AnimationSyncMarkerProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSyncMarkerProperties.h>
#include <AnimationGraph/Nodes/AnimationSyncNodeProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSyncNodeProperties.h>
#include <Base/InitializerList.h>

// 동기 그룹을 읽는 전이와 값 노드의 컴파일이다(Docs/Design/AnimationGraph 18.2·18.8절).
namespace animation_sync_value_compile_tests {

using namespace animation_graph_tools_test;

inline constexpr Guid WalkClip{4, 1};
inline constexpr StringView Feet = "Feet";

Name OptionalName(ToolsEnv& env, StringView text) noexcept {
    return text.IsEmpty() ? Name() : env.N(text);
}

Array<uint8> Between(ToolsEnv& env, StringView group, StringView previous,
                     StringView next) noexcept {
    AnimationSyncBetweenProperties properties;
    properties.syncGroup = OptionalName(env, group);
    properties.previous = OptionalName(env, previous);
    properties.next = OptionalName(env, next);
    return env.Save(properties);
}

Array<uint8> Marker(ToolsEnv& env, StringView group, StringView marker) noexcept {
    AnimationSyncMarkerProperties properties;
    properties.syncGroup = OptionalName(env, group);
    properties.marker = OptionalName(env, marker);
    return env.Save(properties);
}

AnimationStateTransitionProperties Requiring(ToolsEnv& env, StringView group) noexcept {
    AnimationStateTransitionProperties properties;
    properties.requiredSyncGroup = OptionalName(env, group);
    return properties;
}

// 그룹에 들어가는 방법이다.
enum class Joins : uint8 {
    Never,
    ByClip,
    BySyncNode
};

// Run 다음에 Walk가 있는 상태 기계다. Walk의 클립은 joins대로 Feet에 들어간다.
struct WalkDocument : TwoStateDocument {
    WalkDocument(ToolsEnv& environment, Joins joins,
                 const AnimationStateTransitionProperties& properties = {},
                 TestCondition condition = TestCondition::AlwaysFalse) noexcept
        : TwoStateDocument(environment, properties, condition) {
        AddAsset(AnimationReferenceKind::Clip, WalkClip);
        walk = AddEmptyState(machine.graph, "Walk");
        AnimationClipNodeProperties clip;
        clip.clip = {WalkClip};
        if (joins != Joins::Never) {
            clip.syncMethod =
                joins == Joins::ByClip ? AnimationSyncMethod::Group : AnimationSyncMethod::Graph;
        }

        if (joins == Joins::ByClip) {
            clip.syncGroup = env.N(Feet);
        }

        Guid shown = AddTo(walk.graph, AnimationClipNodeKey, env.Save(clip));
        if (joins == Joins::BySyncNode) {
            AnimationSyncNodeProperties sync;
            sync.syncGroup = env.N(Feet);
            const Guid node = AddTo(walk.graph, AnimationSyncNodeKey, env.Save(sync));
            ConnectIn(walk.graph, shown, "Pose", node, "Source");
            shown = node;
        }

        ConnectIn(walk.graph, shown, "Pose", walk.result, "Result");
        (void)Go(machine.graph, run.node, walk.node);
    }

    // Walk에서 Idle로 가는 조건에 값 노드를 잇고 그 노드를 돌려준다.
    Guid AskWith(StringView key, const Array<uint8>& properties, StringView output) noexcept {
        ask = Go(machine.graph, walk.node, idle.node, {}, TestCondition::None);
        const Guid node = AddTo(ask.graph, key, properties);
        ConnectIn(ask.graph, node, output, ask.result, "Result");
        return node;
    }

    bool IsQuiet() noexcept {
        return Compile().IsOk() && diagnostics.items.IsEmpty() && Load();
    }

    bool WarnsAt(Guid node, Guid graph) noexcept {
        return Compile().IsOk() && HasOnly(Code::UnknownSyncGroup, node, graph,
                                           nodegraph::GraphDiagnosticSeverity::Warning);
    }

    Owner walk;
    Owner ask;
};

TEST(AnimationSyncValueCompile_NamesAreRequired) {
    ToolsEnv env;
    REQUIRE(env.ready);
    struct Case {
        StringView key;
        StringView output;
        Array<uint8> properties;
        bool isValid = false;
    };

    Case cases[] = {
        {AnimationSyncBetweenMarkersNodeKey, "Result", Between(env, Feet, "L", "R"), true},
        {AnimationSyncBetweenMarkersNodeKey, "Result", Between(env, "", "L", "R")},
        {AnimationSyncBetweenMarkersNodeKey, "Result", Between(env, Feet, "", "R")},
        {AnimationSyncBetweenMarkersNodeKey, "Result", Between(env, Feet, "L", "")},
        {AnimationSyncMarkerPassedNodeKey, "Result", Marker(env, Feet, "L"), true},
        {AnimationSyncMarkerPassedNodeKey, "Result", Marker(env, "", "L")},
        {AnimationSyncMarkerPassedNodeKey, "Result", Marker(env, Feet, "")},
        {AnimationSyncMarkerTimeNodeKey, "Found", Marker(env, Feet, "L"), true},
        {AnimationSyncMarkerTimeNodeKey, "Found", Marker(env, "", "L")},
        {AnimationSyncMarkerTimeNodeKey, "Found", Marker(env, Feet, "")},
    };
    for (const Case& each : cases) {
        WalkDocument scene(env, Joins::ByClip);
        const Guid node = scene.AskWith(each.key, each.properties, each.output);
        CHECK(each.isValid ? scene.IsQuiet()
                           : scene.FailsOnlyWith(Code::EmptyName, node, scene.ask.graph));
    }
}

TEST(AnimationSyncValueCompile_UnknownGroupsWarn) {
    ToolsEnv env;
    REQUIRE(env.ready);
    for (const Joins joins : {Joins::Never, Joins::ByClip, Joins::BySyncNode}) {
        WalkDocument required(env, joins, Requiring(env, Feet));
        CHECK(joins == Joins::Never ? required.WarnsAt(required.go.node, required.machine.graph)
                                    : required.IsQuiet());
        WalkDocument asked(env, joins);
        const Guid node =
            asked.AskWith(AnimationSyncMarkerPassedNodeKey, Marker(env, Feet, "L"), "Result");
        CHECK(joins == Joins::Never ? asked.WarnsAt(node, asked.ask.graph) : asked.IsQuiet());
    }

    // 이름이 다른 그룹과, 비어 있는 그룹이다.
    WalkDocument other(env, Joins::ByClip, Requiring(env, "Hands"));
    CHECK(other.WarnsAt(other.go.node, other.machine.graph));
    WalkDocument none(env, Joins::Never, Requiring(env, ""));
    CHECK(none.IsQuiet());
}

// 프로그램에 실리지 않는 재생은 그룹에 들어가지 않는다.
TEST(AnimationSyncValueCompile_UnusedPlaybackDoesNotCount) {
    ToolsEnv env;
    REQUIRE(env.ready);
    WalkDocument scene(env, Joins::Never, Requiring(env, Feet));
    AnimationClipNodeProperties clip;
    clip.clip = {WalkClip};
    clip.syncMethod = AnimationSyncMethod::Group;
    clip.syncGroup = env.N(Feet);
    (void)scene.Add(AnimationClipNodeKey, env.Save(clip));
    CHECK(scene.WarnsAt(scene.go.node, scene.machine.graph));
}

// 그룹을 기다리는 전이는 늘 참이어도 막힐 수 있다.
TEST(AnimationSyncValueCompile_ARequiredGroupMayBlock) {
    ToolsEnv env;
    REQUIRE(env.ready);
    AnimationStateTransitionProperties later;
    later.priority = 2;
    for (const bool isRequired : {false, true}) {
        WalkDocument scene(env, Joins::ByClip, Requiring(env, isRequired ? Feet : StringView()),
                           TestCondition::AlwaysTrue);
        const auto behind = scene.Go(scene.machine.graph, scene.idle.node, scene.walk.node, later);
        CHECK(isRequired
                  ? scene.IsQuiet()
                  : scene.Compile().IsOk() &&
                        scene.HasOnly(Code::BlockedTransition, behind.node, scene.machine.graph,
                                      nodegraph::GraphDiagnosticSeverity::Warning));
    }

    for (const bool isRequired : {false, true}) {
        WalkDocument scene(env, Joins::ByClip);
        const Guid graph = scene.machine.graph;
        const auto start = scene.AddJunction(graph, "Start");
        (void)scene.Go(graph, start.node, scene.idle.node,
                       Requiring(env, isRequired ? Feet : StringView()), TestCondition::AlwaysTrue);
        // 입구를 분기점으로 옮긴다.
        for (nodegraph::GraphEdge& edge : scene.Find(graph).edges) {
            edge.toNode = edge.fromNode == scene.machine.result ? start.node : edge.toNode;
        }

        CHECK(isRequired ? scene.Compile().IsOk() &&
                               scene.HasOnly(Code::EntryMayBlock, start.node, graph,
                                             nodegraph::GraphDiagnosticSeverity::Warning)
                         : scene.IsQuiet());
    }
}

} // namespace animation_sync_value_compile_tests
