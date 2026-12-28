#include "AnimationMachineDocumentScene.h"

#include <AnimationGraph/Nodes/AnimationInputPoseProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationInputPoseProperties.h>
#include <AnimationGraphTools/AnimationGraphMembers.h>
#include <Base/InitializerList.h>

// 문서의 멤버를 모으는 시험이다(Docs/Design/AnimationGraph 24.7절).
namespace animation_graph_members_tests {

using namespace animation_graph_tools_test;

// 속성 name만 정한 노드의 Record다.
Array<uint8> NamedProperties(ToolsEnv& env, StringView type, StringView name) noexcept {
    const AnimationNodeType* found = env.documentNodes.Catalog().Find(env.N(type));
    if (found == nullptr || found->properties == nullptr) {
        platform::Fatal("Animation member test node type has no properties");
    }

    nodegraph::NodePropertyWriter writer(env.Memory(), found->properties());
    CHECK(writer.WriteText("name", name));
    auto bytes = writer.Finish();
    if (!bytes) {
        platform::Fatal("Animation member test properties were not written");
    }

    return Move(bytes.Value());
}

Guid AddNamed(GraphScene& scene, Guid graph, StringView type, StringView name) noexcept {
    return scene.AddTo(graph, type, NamedProperties(scene.env, type, name));
}

bool Collect(GraphScene& scene, AnimationGraphMemberList& out) noexcept {
    ToolsEnv& env = scene.env;
    return nodegraph::CanonicalizeGraphDocument(scene.document, nullptr, env.assets.names,
                                                env.Memory()) &&
           CollectAnimationGraphMembers(scene.document, env.documentNodes.Catalog(), env.Memory(),
                                        out);
}

// 목록에서 graph의 번호다. 없으면 NoParent다.
uint32 IndexOf(const AnimationGraphMemberList& members, Guid graph) noexcept {
    for (usize index = 0; index < members.graphs.Size(); ++index) {
        if (members.graphs[index].graph == graph) {
            return static_cast<uint32>(index);
        }
    }

    return AnimationGraphMemberGraph::NoParent;
}

bool IsChildOf(const AnimationGraphMemberList& members, const MachineDocument::Owner& child,
               Guid parent) noexcept {
    const uint32 index = IndexOf(members, child.graph);
    const uint32 parentIndex = IndexOf(members, parent);
    return index != AnimationGraphMemberGraph::NoParent && parentIndex < index &&
           members.graphs[index].parent == parentIndex && members.graphs[index].owner == child.node;
}

TEST(AnimationGraphMembers_GraphsFormATree) {
    ToolsEnv env;
    REQUIRE(env.ready);
    TwoStateDocument scene(env);
    const MachineDocument::Owner blend = scene.AddCrossfade(scene.go.node);
    const Guid holder = scene.Add(nodegraph::CollapsedNodeTypeName, scene.NoProperties());
    (void)scene.AddCollapsed(holder, InnerGraphId, "In", "Out");
    AnimationGraphMemberList members(env.Memory());
    REQUIRE(Collect(scene, members));
    REQUIRE(members.graphs.Size() == scene.document.graphs.Size());
    CHECK(members.graphs[0].graph == MainGraphId && members.graphs[0].owner == Guid{} &&
          members.graphs[0].parent == AnimationGraphMemberGraph::NoParent);
    CHECK(IsChildOf(members, scene.machine, MainGraphId));
    CHECK(IsChildOf(members, scene.idle, scene.machine.graph));
    CHECK(IsChildOf(members, scene.run, scene.machine.graph));
    CHECK(IsChildOf(members, scene.go, scene.machine.graph));
    CHECK(IsChildOf(members, blend, scene.machine.graph));
    CHECK(IsChildOf(members, {holder, InnerGraphId, Guid{}}, MainGraphId));

    // 상태의 차례는 노드의 차례고, 한 전이의 두 그래프는 역할의 차례다.
    CHECK(IndexOf(members, scene.idle.graph) < IndexOf(members, scene.run.graph));
    CHECK(IndexOf(members, blend.graph) == IndexOf(members, scene.go.graph) + 1);
    CHECK(members.inputPoses.IsEmpty() && members.layers.IsEmpty());
}

// 주인이 없거나 서로 물린 그래프는 나오지 않고, 모으는 일이 끝난다.
TEST(AnimationGraphMembers_LeavesOutUnreachableGraphs) {
    ToolsEnv env;
    REQUIRE(env.ready);
    TwoStateDocument scene(env);
    const usize reachable = scene.document.graphs.Size();
    (void)scene.AddOwnedGraph(Guid{NodeIdHigh, 9999}, AnimationGraphRole::State);
    const MachineDocument::Owner first = scene.AddMachine("First");
    const MachineDocument::Owner second = scene.AddMachine("Second", first.graph);
    scene.Find(first.graph).ownerNode = second.node;
    AnimationGraphMemberList members(env.Memory());
    REQUIRE(CollectAnimationGraphMembers(scene.document, env.documentNodes.Catalog(), env.Memory(),
                                         members));
    CHECK(members.graphs.Size() == reachable);
    CHECK(IndexOf(members, first.graph) == AnimationGraphMemberGraph::NoParent);
    CHECK(IndexOf(members, second.graph) == AnimationGraphMemberGraph::NoParent);
}

TEST(AnimationGraphMembers_NamedNodesAreSorted) {
    ToolsEnv env;
    REQUIRE(env.ready);
    TwoStateDocument scene(env);
    const Guid upper = AddNamed(scene, MainGraphId, AnimationInputPoseNodeKey, "Upper");
    const Guid base = AddNamed(scene, MainGraphId, AnimationInputPoseNodeKey, "base");
    const Guid empty = AddNamed(scene, MainGraphId, AnimationInputPoseNodeKey, "");
    const Guid late = AddNamed(scene, scene.run.graph, AnimationLayerNodeKey, "Hands");
    const Guid early = AddNamed(scene, MainGraphId, AnimationLayerNodeKey, "Aim");
    // 부르는 노드는 레이어가 아니다. 읽을 수 없는 노드는 뺀다.
    (void)AddNamed(scene, MainGraphId, AnimationCallGraphNodeKey, "Call");
    const Guid broken = AddNamed(scene, MainGraphId, AnimationLayerNodeKey, "Broken");
    Array<uint8>& bytes = scene.Node(broken).properties.bytes;
    REQUIRE(bytes.TryResize(bytes.Size() / 2));

    AnimationGraphMemberList members(env.Memory());
    REQUIRE(CollectAnimationGraphMembers(scene.document, env.documentNodes.Catalog(), env.Memory(),
                                         members));
    REQUIRE(members.inputPoses.Size() == 3 && members.layers.Size() == 2);
    CHECK(members.inputPoses[0].place.node == empty && members.inputPoses[0].name.IsEmpty());
    CHECK(members.inputPoses[1].place.node == base && members.inputPoses[1].name.View() == "base");
    CHECK(members.inputPoses[2].place.node == upper);
    CHECK(members.layers[0].place.node == early && members.layers[0].place.graph == MainGraphId);
    CHECK(members.layers[1].place.node == late && members.layers[1].place.graph == scene.run.graph);

    // 다시 모으면 앞의 것을 비운다.
    GraphScene other(env);
    REQUIRE(Collect(other, members));
    CHECK(members.graphs.Size() == 1 && members.inputPoses.IsEmpty() && members.layers.IsEmpty());
}

TEST(AnimationGraphMembers_ParameterReaders) {
    ToolsEnv env;
    REQUIRE(env.ready);
    TwoStateDocument scene(env);
    const Guid main = scene.Add("Animation.Parameter.Float", env.ParameterName("Speed"));
    const Guid inner =
        scene.AddTo(scene.go.graph, "Animation.Parameter.Bool", env.ParameterName("speed"));
    (void)scene.Add("Animation.Parameter.Float", env.ParameterName("Speed_2"));
    (void)scene.Add("Animation.Parameter.Float", env.ParameterName(""));
    // 이름이 같은 다른 노드는 읽는 것이 아니다.
    (void)AddNamed(scene, MainGraphId, AnimationInputPoseNodeKey, "Speed");
    Array<AnimationGraphMemberNode> readers(env.Memory());
    const AnimationGraphCatalog& catalog = env.documentNodes.Catalog();
    REQUIRE(
        CollectAnimationParameterReaders(scene.document, catalog, "SPEED", env.Memory(), readers));
    REQUIRE(readers.Size() == 2);
    CHECK(readers[0].graph == MainGraphId && readers[0].node == main);
    CHECK(readers[1].graph == scene.go.graph && readers[1].node == inner);

    for (const StringView name : {StringView(), StringView("None"), StringView("Missing")}) {
        REQUIRE(
            CollectAnimationParameterReaders(scene.document, catalog, name, env.Memory(), readers));
        CHECK(readers.IsEmpty());
    }
}

} // namespace animation_graph_members_tests
