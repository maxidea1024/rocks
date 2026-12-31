#include "AnimationCallTestScene.h"

#include <AnimationGraph/Nodes/AnimationLayerProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationLayerProperties.h>
#include <AnimationGraphTools/AnimationGraphCallNodes.h>
#include <NodeGraph/GraphNameOrder.h>

// 부르는 노드를 모으는 시험이다(Docs/Design/AnimationGraph 23.7절).
namespace animation_graph_call_nodes_tests {

using namespace animation_graph_tools_test;

struct CallNodesScene {
    explicit CallNodesScene(ToolsEnv& environment) noexcept
        : env(environment), scene(environment), calls(environment.Memory()) {
    }

    bool Collect() noexcept {
        return static_cast<bool>(
            CollectAnimationCallNodes(scene.document, env.documentNodes, env.Memory(), calls));
    }

    ToolsEnv& env;
    TwoStateDocument scene;
    Array<AnimationGraphCallNode> calls;
};

// 하위 그래프의 것도, 결과에 이어지지 않은 것도 이름순으로 모은다.
TEST(AnimationGraphCallNodes_ListsCallsAndLayers) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CallNodesScene bench(env);
    REQUIRE(bench.Collect());
    CHECK(bench.calls.IsEmpty());

    const CallPin pins[] = {{"Recoil"}, {"Gone", AnimationValueType::Bool}};
    const Guid idle = bench.scene.idle.graph;
    const Guid upper = bench.scene.AddTo(idle, AnimationCallGraphNodeKey,
                                         CallOf(env, CalledGraphId, {}, pins, "Upper"));
    AnimationLayerProperties layer(env.Memory());
    layer.name = env.N("Aim");
    layer.graph = {OtherCalledGraphId};
    const Guid aim = bench.scene.AddTo(MainGraphId, AnimationLayerNodeKey, env.Save(layer));
    REQUIRE(bench.Collect() && bench.calls.Size() == 2);

    const AnimationGraphCallNode& first = bench.calls[0];
    CHECK(first.name.View() == "Aim" && first.graph.value == OtherCalledGraphId);
    CHECK(first.place.graph == MainGraphId && first.place.node == aim && first.pins.IsEmpty());
    CHECK(!first.isUsed && !bench.calls[1].isUsed);
    CHECK(first.isLayer && !bench.calls[1].isLayer);
    const AnimationGraphCallNode& second = bench.calls[1];
    CHECK(second.name.View() == "Upper" && second.graph.value == CalledGraphId);
    CHECK(second.place.graph == idle && second.place.node == upper);
    REQUIRE(second.pins.Size() == 2);
    CHECK(second.pins[0] == env.N("Recoil") && second.pins[1] == env.N("Gone"));
}

// 이름이나 그래프가 없는 노드도 든다. 읽을 수 없는 노드는 뺀다. 이름이 같으면 id 순이다.
TEST(AnimationGraphCallNodes_KeepsUnfinishedNodes) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CallNodesScene bench(env);
    const Guid unnamed =
        bench.scene.Add(AnimationCallGraphNodeKey, CallOf(env, Guid{}, {}, {}, ""));
    const Guid left = bench.scene.Add(AnimationCallGraphNodeKey, CallOf(env, CalledGraphId));
    const Guid right = bench.scene.Add(AnimationCallGraphNodeKey, CallOf(env, CalledGraphId));
    const Guid broken = bench.scene.Add(AnimationCallGraphNodeKey, CallOf(env, CalledGraphId));
    const uint8 garbage[] = {1, 2, 3};
    nodegraph::GraphNode& node = bench.scene.Node(broken);
    node.properties.bytes.Clear();
    REQUIRE(node.properties.bytes.TryAppend(Span<const uint8>(garbage)));

    REQUIRE(bench.Collect() && bench.calls.Size() == 3);
    CHECK(bench.calls[0].place.node == unnamed && bench.calls[0].graph.IsNull());
    const bool isOrdered = nodegraph::CompareGuid(left, right) < 0;
    CHECK(bench.calls[1].place.node == (isOrdered ? left : right));
    CHECK(bench.calls[2].place.node == (isOrdered ? right : left));
}

// 선, 저장한 자세, 하위 그래프를 따라 결과가 쓰는 것을 안다.
TEST(AnimationGraphCallNodes_KnowsWhatTheResultUses) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CallNodesScene bench(env);
    TwoStateDocument& scene = bench.scene;
    const auto addCall = [&](Guid graph, StringView name) noexcept {
        return scene.AddTo(graph, AnimationCallGraphNodeKey,
                           CallOf(env, CalledGraphId, {}, {}, name));
    };
    const auto isUsed = [&bench](Guid node) noexcept {
        for (const AnimationGraphCallNode& call : bench.calls) {
            if (call.place.node == node) {
                return call.isUsed;
            }
        }

        return false;
    };

    // 결과에 아무것도 잇지 않은 상태와, 저장한 자세를 읽는 상태다.
    const auto direct = scene.AddEmptyState(scene.machine.graph, "Direct");
    const Guid shown = addCall(direct.graph, "Shown");
    scene.ConnectIn(direct.graph, shown, CallOutputPin, direct.result, "Result");
    const Guid loose = addCall(direct.graph, "Shown");

    const Guid kept = scene.Add(AnimationSavePoseNodeKey, env.SavedPoseName("Kept"));
    const Guid saved = addCall(MainGraphId, "Saved");
    scene.Connect(saved, CallOutputPin, kept, "Source");
    const auto reads = scene.AddEmptyState(scene.machine.graph, "Reads");
    const Guid reader =
        scene.AddTo(reads.graph, AnimationUsePoseNodeKey, env.SavedPoseName("Kept"));

    REQUIRE(bench.Collect());
    CHECK(isUsed(shown) && !isUsed(loose) && !isUsed(saved));
    scene.ConnectIn(reads.graph, reader, "Pose", reads.result, "Result");
    REQUIRE(bench.Collect());
    CHECK(isUsed(saved));
}

// 전이 그래프는 그것으로 섞는, 끄지 않은 전이의 것만 쓰인다.
TEST(AnimationGraphCallNodes_KnowsWhichTransitionGraphsPlay) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CallNodesScene bench(env);
    TwoStateDocument& scene = bench.scene;
    AnimationStateTransitionProperties off = BlendsWithGraph();
    off.disabled = true;
    const AnimationStateTransitionProperties modes[] = {BlendsWithGraph(), {}, off};
    const StringView names[] = {"A", "B", "C"};
    for (usize index = 0; index < 3; ++index) {
        const auto transition =
            scene.Go(scene.machine.graph, scene.run.node, scene.idle.node, modes[index]);
        const auto blend = scene.AddEmptyTransitionGraph(transition.node);
        const Guid call = scene.AddTo(blend.graph, AnimationCallGraphNodeKey,
                                      CallOf(env, CalledGraphId, {}, {}, names[index]));
        scene.ConnectIn(blend.graph, call, CallOutputPin, blend.result, "Result");
    }

    REQUIRE(bench.Collect() && bench.calls.Size() == 3);
    CHECK(bench.calls[0].isUsed && !bench.calls[1].isUsed && !bench.calls[2].isUsed);
}

// 분기점으로 가는 전이는 섞지 않는다. 별칭을 거쳐 가도 같다.
TEST(AnimationGraphCallNodes_IgnoresTransitionGraphsIntoJunctions) {
    ToolsEnv env;
    REQUIRE(env.ready);
    CallNodesScene bench(env);
    TwoStateDocument& scene = bench.scene;
    const Guid machine = scene.machine.graph;
    const Guid junction = scene.AddJunction(machine, "Turn").node;
    const Guid toJunction = scene.AddTo(machine, AnimationStateAliasNodeKey,
                                        scene.AliasOf(Span<const Guid>(&junction, 1)));
    const Guid toState = scene.AddTo(machine, AnimationStateAliasNodeKey,
                                     scene.AliasOf(Span<const Guid>(&scene.idle.node, 1)));
    const Guid ends[] = {junction, toJunction, toState};
    const StringView names[] = {"A", "B", "C"};
    for (usize index = 0; index < 3; ++index) {
        const auto transition = scene.Go(machine, scene.run.node, ends[index], BlendsWithGraph());
        const auto blend = scene.AddEmptyTransitionGraph(transition.node);
        const Guid call = scene.AddTo(blend.graph, AnimationCallGraphNodeKey,
                                      CallOf(env, CalledGraphId, {}, {}, names[index]));
        scene.ConnectIn(blend.graph, call, CallOutputPin, blend.result, "Result");
    }

    REQUIRE(bench.Collect() && bench.calls.Size() == 3);
    CHECK(!bench.calls[0].isUsed && !bench.calls[1].isUsed && bench.calls[2].isUsed);
}

} // namespace animation_graph_call_nodes_tests
