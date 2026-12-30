#include "AnimationDocumentPrint.h"
#include "AnimationNamedNodeScene.h"

#include <AnimationGraphTools/AnimationMachineSelection.h>
#include <AnimationGraphTools/AnimationStateMachineEdits.h>
#include <Base/InitializerList.h>
#include <NodeGraph/GraphOwnership.h>
#include <NodeGraph/NodePropertyReader.h>

// 자기 전이를 만들고 전이를 뒤집고 끄는 명령과, 고른 노드로 할 수 있는 것의
// 시험이다(Docs/Design/AnimationGraph 25.4절).
namespace animation_state_machine_edits_tests {

using namespace animation_graph_tools_test;

struct MachineEditScene : NamedNodeScene {
    explicit MachineEditScene(ToolsEnv& environment) noexcept
        : NamedNodeScene(environment), machine(document.machine.graph) {
    }

    nodegraph::GraphReadView View() const noexcept {
        return nodegraph::GraphReadView(document.document, env.documentNodes.Registry());
    }

    Result<void> SelfTransitions(Span<const Guid> states,
                                 nodegraph::GraphCommandList& out) noexcept {
        return BuildAnimationSelfTransitions(View(), edit->layout, env.documentNodes.Catalog(),
                                             machine, states, edit->ids, env.Memory(), out);
    }

    Result<void> Reverse(Span<const Guid> transitions, nodegraph::GraphCommandList& out) noexcept {
        return BuildAnimationTransitionReverse(View(), env.documentNodes.Catalog(), machine,
                                               transitions, env.Memory(), out);
    }

    Result<void> Disable(Span<const Guid> transitions, bool isDisabled,
                         nodegraph::GraphCommandList& out) noexcept {
        return BuildAnimationTransitionDisabled(View(), env.documentNodes.Catalog(), machine,
                                                transitions, isDisabled, env.Memory(), out);
    }

    AnimationMachineSelection Select(Span<const Guid> nodes) noexcept {
        AnimationMachineSelection selection;
        CHECK(ReadAnimationMachineSelection(View(), env.documentNodes.Catalog(), machine, nodes,
                                            env.Memory(), selection));
        return selection;
    }

    bool ReverseBothWays(Span<const Guid> transitions) noexcept {
        nodegraph::GraphCommandList list(env.Memory());
        return Reverse(transitions, list).IsOk() && RunsBothWays(*edit, list);
    }

    // transition이 from에서 to로 가고 다른 간선이 없는지다.
    bool Goes(Guid from, Guid transition, Guid to) noexcept {
        usize into = 0;
        usize out = 0;
        bool matches = true;
        for (const nodegraph::GraphEdge& edge : document.Find(machine).edges) {
            if (edge.toNode == transition) {
                ++into;
                matches = matches && edge.fromNode == from;
            }

            if (edge.fromNode == transition) {
                ++out;
                matches = matches && edge.toNode == to;
            }
        }

        return matches && into == 1 && out == 1;
    }

    // name인 노드다.
    Guid Find(StringView type, StringView name) noexcept {
        for (const nodegraph::GraphNode& node : document.Find(machine).nodes) {
            if (node.type == env.N(type) && TextIs(node.id, "name", name)) {
                return node.id;
            }
        }

        return Guid{};
    }

    Vec2 PositionOf(Guid id) const noexcept {
        for (const nodegraph::GraphLayout& graph : edit->layout.graphs) {
            for (const nodegraph::NodeLayout& node : graph.nodes) {
                if (node.node == id) {
                    return node.position;
                }
            }
        }

        return Vec2();
    }

    void Place(Guid id, Vec2 position) noexcept {
        for (nodegraph::GraphLayout& graph : edit->layout.graphs) {
            for (nodegraph::NodeLayout& node : graph.nodes) {
                node.position = node.node == id ? position : node.position;
            }
        }
    }

    Guid machine;
};

// alias에서 나가는 하나뿐인 전이다.
Guid TransitionFrom(MachineEditScene& scene, Guid alias) noexcept {
    Guid found;
    for (const nodegraph::GraphEdge& edge : scene.document.Find(scene.machine).edges) {
        if (edge.fromNode == alias) {
            CHECK(found == Guid{});
            found = edge.toNode;
        }
    }

    return found;
}

void CheckSelfTransition(MachineEditScene& scene, StringView aliasName, Guid state) noexcept {
    ToolsEnv& env = scene.env;
    const Guid alias = scene.Find(AnimationStateAliasNodeKey, aliasName);
    REQUIRE(!(alias == Guid{}));
    const AnimationGraphCatalog& catalog = env.documentNodes.Catalog();
    const nodegraph::GraphNode& aliasNode = scene.document.Node(alias);
    auto aliasReader = OpenAnimationNodeProperties(*catalog.Find(aliasNode.type),
                                                   aliasNode.properties.bytes.View(), env.Memory());
    REQUIRE(aliasReader);
    Array<Guid> states(env.Memory());
    REQUIRE(aliasReader.Value().ReadGuidArray("states", states));
    CHECK(states.Size() == 1 && states[0] == state);
    auto all = aliasReader.Value().ReadBool("allStates", false);
    CHECK(all && !all.Value());

    const Guid transition = TransitionFrom(scene, alias);
    REQUIRE(!(transition == Guid{}));
    CHECK(scene.Goes(alias, transition, state));
    const nodegraph::GraphNode& node = scene.document.Node(transition);
    auto reader = OpenAnimationNodeProperties(*catalog.Find(node.type),
                                              node.properties.bytes.View(), env.Memory());
    REQUIRE(reader);
    auto allowSelf = reader.Value().ReadBool("allowSelf", false);
    auto minimum = reader.Value().ReadFloat("minTimeBeforeReentry", -1.0f);
    CHECK(allowSelf && allowSelf.Value());
    CHECK(minimum && minimum.Value() == 0.0f);
    CHECK(nodegraph::FindOwnedGraph(scene.document.document, transition,
                                    static_cast<uint32>(AnimationGraphRole::Condition)) != nullptr);
    CHECK(nodegraph::FindOwnedGraph(scene.document.document, transition,
                                    static_cast<uint32>(AnimationGraphRole::Transition)) ==
          nullptr);
}

TEST(AnimationStateMachineEdits_SelfTransitions) {
    ToolsEnv env;
    REQUIRE(env.ready);
    MachineEditScene scene(env);
    const Guid idle = scene.document.idle.node;
    const Guid run = scene.document.run.node;
    const Guid fall = scene.document.AddState(scene.machine, "Fall").node;
    REQUIRE(scene.Open());
    scene.Place(run, Vec2(320.0f, 40.0f));
    nodegraph::GraphCommandList list(env.Memory());
    const Guid states[] = {idle, run, fall};
    REQUIRE(scene.SelfTransitions(states, list));
    REQUIRE(RunsBothWays(*scene.edit, list));
    CheckSelfTransition(scene, "Self", idle);
    CheckSelfTransition(scene, "Self_1", run);
    CheckSelfTransition(scene, "Self_2", fall);
    CHECK(scene.PositionOf(scene.Find(AnimationStateAliasNodeKey, "Self_1")) ==
          Vec2(520.0f, -60.0f));
    // 조건이 비었다는 경고만 있고 오류는 없다.
    CHECK(scene.document.Compile());
}

TEST(AnimationStateMachineEdits_SelfNamesAvoidOtherNames) {
    ToolsEnv env;
    REQUIRE(env.ready);
    MachineEditScene scene(env);
    // 상태, 분기점, 별칭은 이름을 함께 쓴다. 다른 상태 기계의 이름은 상관없다.
    (void)scene.document.AddState(scene.machine, "self");
    const MachineDocument::Owner other = scene.document.AddMachine("Other");
    (void)scene.document.AddState(other.graph, "Self_1");
    REQUIRE(scene.Open());
    nodegraph::GraphCommandList list(env.Memory());
    REQUIRE(scene.SelfTransitions({&scene.document.run.node, 1}, list));
    REQUIRE(RunsBothWays(*scene.edit, list));
    CheckSelfTransition(scene, "Self_1", scene.document.run.node);
}

TEST(AnimationStateMachineEdits_SelfTransitionsNeedStates) {
    ToolsEnv env;
    REQUIRE(env.ready);
    MachineEditScene scene(env);
    const Guid junction = scene.document.AddJunction(scene.machine, "Fork").node;
    const Guid alias = scene.document.AddAlias(scene.machine, {}, true);
    REQUIRE(scene.Open());
    for (const Guid& wrong : {junction, alias, scene.document.go.node,
                              scene.document.machine.result, scene.document.machine.node, Guid{}}) {
        nodegraph::GraphCommandList list(env.Memory());
        auto built = scene.SelfTransitions({&wrong, 1}, list);
        CHECK(!built && built.Error() == ErrorCode::InvalidArgument);
    }

    nodegraph::GraphCommandList list(env.Memory());
    CHECK(scene.SelfTransitions({}, list) && list.Size() == 0);
}

TEST(AnimationStateMachineEdits_ReverseTwiceIsTheSame) {
    ToolsEnv env;
    REQUIRE(env.ready);
    MachineEditScene scene(env);
    const Guid idle = scene.document.idle.node;
    const Guid run = scene.document.run.node;
    const Guid go = scene.document.go.node;
    const Guid second = scene.document.Go(scene.machine, idle, run, BlendsWithGraph()).node;
    (void)scene.document.AddCrossfade(second);
    REQUIRE(scene.Open());
    StringBuilder<> before(env.Memory());
    REQUIRE(PrintDocument(*scene.edit, before));

    const Guid both[] = {go, second};
    REQUIRE(scene.ReverseBothWays(both));
    CHECK(scene.Goes(run, go, idle) && scene.Goes(run, second, idle));
    for (const AnimationGraphRole role :
         {AnimationGraphRole::Condition, AnimationGraphRole::Transition}) {
        CHECK(nodegraph::FindOwnedGraph(scene.document.document, second,
                                        static_cast<uint32>(role)) != nullptr);
    }

    CHECK(scene.document.Compile());
    REQUIRE(scene.ReverseBothWays(both));
    StringBuilder<> after(env.Memory());
    REQUIRE(PrintDocument(*scene.edit, after));
    CHECK(after.View() == before.View());
}

TEST(AnimationStateMachineEdits_ReverseAtAliasesAndJunctions) {
    ToolsEnv env;
    REQUIRE(env.ready);
    MachineEditScene scene(env);
    const Guid idle = scene.document.idle.node;
    const Guid run = scene.document.run.node;
    const Guid alias = scene.document.AddAlias(scene.machine, {&idle, 1});
    const Guid junction = scene.document.AddJunction(scene.machine, "Fork").node;
    const Guid fromAlias = scene.document.Go(scene.machine, alias, run).node;
    const Guid toJunction = scene.document.Go(scene.machine, run, junction).node;
    const Guid onward = scene.document.Go(scene.machine, junction, idle).node;
    REQUIRE(scene.Open());
    REQUIRE(scene.ReverseBothWays({&fromAlias, 1}));
    CHECK(scene.Goes(run, fromAlias, alias));
    // 한쪽만 뒤집어도 나머지는 그대로다.
    CHECK(scene.Goes(run, toJunction, junction) && scene.Goes(junction, onward, idle));
    const Guid both[] = {toJunction, onward};
    REQUIRE(scene.ReverseBothWays(both));
    CHECK(scene.Goes(junction, toJunction, run) && scene.Goes(idle, onward, junction));
    CHECK(scene.document.Compile());
}

TEST(AnimationStateMachineEdits_ReverseNeedsArrows) {
    ToolsEnv env;
    REQUIRE(env.ready);
    MachineEditScene scene(env);
    // 한쪽만 이어진 전이는 화살표가 아니다.
    const Guid loose =
        scene.document.AddTransition(scene.machine, {}, TestCondition::AlwaysTrue).node;
    scene.document.ConnectIn(scene.machine, scene.document.run.node, "Out", loose, "From");
    REQUIRE(scene.Open());
    for (const Guid& wrong :
         {loose, scene.document.idle.node, scene.document.machine.result, Guid{}}) {
        const Guid both[] = {scene.document.go.node, wrong};
        nodegraph::GraphCommandList list(env.Memory());
        auto built = scene.Reverse(both, list);
        CHECK(!built && built.Error() == ErrorCode::InvalidArgument);
    }
}

// 다른 속성은 그대로이고, 이미 그런 전이는 건드리지 않는다.
TEST(AnimationStateMachineEdits_DisableKeepsOtherProperties) {
    ToolsEnv env;
    REQUIRE(env.ready);
    MachineEditScene scene(env);
    AnimationStateTransitionProperties properties;
    properties.priority = 5;
    properties.duration = 0.75f;
    properties.disabled = true;
    const Guid idle = scene.document.idle.node;
    const Guid go = scene.document.go.node;
    const Guid off =
        scene.document.Go(scene.machine, scene.document.run.node, idle, properties).node;
    REQUIRE(scene.Open());
    StringBuilder<> before(env.Memory());
    REQUIRE(PrintDocument(*scene.edit, before));

    const Guid both[] = {go, off};
    nodegraph::GraphCommandList enable(env.Memory());
    REQUIRE(scene.Disable(both, false, enable));
    CHECK(enable.Size() == 1);
    REQUIRE(RunsBothWays(*scene.edit, enable));
    const nodegraph::GraphNode& node = scene.document.Node(off);
    auto reader = OpenAnimationNodeProperties(*env.documentNodes.Catalog().Find(node.type),
                                              node.properties.bytes.View(), env.Memory());
    REQUIRE(reader);
    const auto disabled = reader.Value().ReadBool("disabled", true);
    const auto priority = reader.Value().ReadInteger("priority", 0);
    const auto duration = reader.Value().ReadFloat("duration", 0.0f);
    CHECK(disabled && !disabled.Value());
    CHECK(priority && priority.Value() == 5);
    CHECK(duration && duration.Value() == 0.75f);

    nodegraph::GraphCommandList disable(env.Memory());
    REQUIRE(scene.Disable({&off, 1}, true, disable));
    REQUIRE(RunsBothWays(*scene.edit, disable));
    StringBuilder<> after(env.Memory());
    REQUIRE(PrintDocument(*scene.edit, after));
    CHECK(after.View() == before.View());

    for (const Guid& wrong : {idle, scene.document.machine.result, Guid{}}) {
        nodegraph::GraphCommandList list(env.Memory());
        auto built = scene.Disable({&wrong, 1}, true, list);
        CHECK(!built && built.Error() == ErrorCode::InvalidArgument);
    }
}

TEST(AnimationMachineSelection_Kinds) {
    ToolsEnv env;
    REQUIRE(env.ready);
    MachineEditScene scene(env);
    const Guid idle = scene.document.idle.node;
    const Guid run = scene.document.run.node;
    const Guid go = scene.document.go.node;
    const Guid alias = scene.document.AddAlias(scene.machine, {&idle, 1});
    const Guid loose =
        scene.document.AddTransition(scene.machine, {}, TestCondition::AlwaysTrue).node;
    REQUIRE(scene.Open());

    const Guid states[] = {idle, run};
    AnimationMachineSelection selection = scene.Select(states);
    CHECK(selection.isStates && !selection.isTransitions && !selection.isReversible);
    CHECK(!selection.hasEnabled && !selection.hasDisabled);

    // 이어지지 않은 전이는 켜고 끌 수는 있고 뒤집을 수는 없다.
    selection = scene.Select({&go, 1});
    CHECK(!selection.isStates && selection.isTransitions && selection.isReversible);
    const Guid transitions[] = {go, loose};
    selection = scene.Select(transitions);
    CHECK(selection.isTransitions && !selection.isReversible && selection.hasEnabled);

    const Guid transitionFirst[] = {go, idle};
    const Guid stateFirst[] = {idle, go};
    const Guid withAlias[] = {idle, alias};
    const Guid withMissing[] = {go, Guid{9, 9}};
    for (const Span<const Guid> mixed :
         {Span<const Guid>(transitionFirst), Span<const Guid>(stateFirst),
          Span<const Guid>(withAlias), Span<const Guid>(withMissing), Span<const Guid>()}) {
        selection = scene.Select(mixed);
        CHECK(!selection.isStates && !selection.isTransitions && !selection.isReversible);
        CHECK(!selection.hasEnabled && !selection.hasDisabled);
        CHECK(selection.blendTransition == Guid{});
    }
}

TEST(AnimationMachineSelection_Transitions) {
    ToolsEnv env;
    REQUIRE(env.ready);
    MachineEditScene scene(env);
    const Guid idle = scene.document.idle.node;
    const Guid run = scene.document.run.node;
    const Guid go = scene.document.go.node;
    const Guid blends = scene.document.Go(scene.machine, idle, run, BlendsWithGraph()).node;
    const Guid empty = scene.document.Go(scene.machine, idle, run, BlendsWithGraph()).node;
    const Guid blendGraph = scene.document.AddCrossfade(blends).graph;
    AnimationStateTransitionProperties properties;
    properties.disabled = true;
    const Guid off = scene.document.Go(scene.machine, run, idle, properties).node;
    REQUIRE(scene.Open());

    AnimationMachineSelection selection = scene.Select({&off, 1});
    CHECK(!selection.hasEnabled && selection.hasDisabled);
    const Guid both[] = {go, off};
    selection = scene.Select(both);
    CHECK(selection.hasEnabled && selection.hasDisabled);

    selection = scene.Select({&blends, 1});
    CHECK(selection.blendTransition == blends && selection.blendGraph == blendGraph);
    selection = scene.Select({&empty, 1});
    CHECK(selection.blendTransition == empty && selection.blendGraph == Guid{});
    CHECK(scene.Select({&go, 1}).blendTransition == Guid{});
    const Guid two[] = {blends, empty};
    CHECK(scene.Select(two).blendTransition == Guid{});

    // 읽을 수 없는 전이는 켜진 것도 끈 것도 아니다.
    for (nodegraph::GraphNode& node : scene.document.Find(scene.machine).nodes) {
        if (node.id == off) {
            REQUIRE(node.properties.bytes.TryResize(3));
        }
    }

    selection = scene.Select({&off, 1});
    CHECK(selection.isTransitions && selection.isReversible);
    CHECK(!selection.hasEnabled && !selection.hasDisabled);
}

} // namespace animation_state_machine_edits_tests
