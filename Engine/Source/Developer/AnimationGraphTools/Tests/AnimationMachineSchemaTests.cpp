#include "AnimationGraphEditTestScene.h"
#include "AnimationGraphSumNode.h"
#include "AnimationMachineDocumentScene.h"

#include <AnimationGraphTools/AnimationTransitionGraph.h>
#include <Base/InitializerList.h>
#include <NodeGraph/GraphIdMapping.h>
#include <NodeGraph/GraphOwnership.h>
#include <NodeGraph/NodePropertyReader.h>

// 화면에서 상태 기계를 만들고 고치는 규칙의 시험이다(Docs/Design/AnimationGraph 16.3절).
namespace animation_machine_schema_tests {

using namespace animation_graph_tools_test;

const nodegraph::RegisteredNodeType& TypeOf(ToolsEnv& env, StringView key) noexcept {
    const nodegraph::RegisteredNodeType* found =
        env.documentNodes.Registry().FindNodeType(env.N(AnimationGraphDomainName), env.N(key));
    if (found == nullptr) {
        platform::Fatal("Animation machine test node type is not registered");
    }

    return *found;
}

// 메뉴가 만드는 것과 같은 명령으로 노드와 하위 그래프를 넣는다.
Guid Create(EditScene& edit, Guid graph, StringView type) noexcept {
    GraphScene& scene = edit.scene;
    ToolsEnv& env = scene.env;
    nodegraph::GraphNode node(env.Memory());
    node.type = env.N(type);
    node.typeSchemaVersion = 1;
    const Array<uint8> properties = NewProperties(scene, type, true);
    CHECK(node.properties.bytes.TryAppend(properties.View()));
    auto id = edit.ids.Next();
    if (!id) {
        platform::Fatal("Animation machine test id was not made");
    }

    node.id = id.Value();
    nodegraph::NodeLayout layout(env.Memory());
    layout.node = node.id;
    nodegraph::GraphCommandList list(env.Memory());
    CHECK(list.AddNode(graph, node, layout));
    const nodegraph::GraphReadView view(scene.document, env.documentNodes.Registry());
    CHECK(nodegraph::AppendOwnedGraphs(view, node.type, node.id, edit.ids, list));
    CHECK(edit.Execute(list));
    return node.id;
}

const nodegraph::Graph* OwnedGraph(const GraphScene& scene, Guid node,
                                   AnimationGraphRole role) noexcept {
    return nodegraph::FindOwnedGraph(scene.document, node, static_cast<uint32>(role));
}

TEST(AnimationMachineSchema_NewNodesBringTheirGraphs) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    EditScene edit(scene);
    REQUIRE(edit.ready);
    const Guid machine = Create(edit, MainGraphId, AnimationStateMachineNodeKey);
    const nodegraph::Graph* states = OwnedGraph(scene, machine, AnimationGraphRole::StateMachine);
    REQUIRE(states != nullptr && states->nodes.Size() == 1);
    CHECK(states->nodes[0].type == env.N(AnimationStateEntryNodeKey));
    const Guid statesId = states->id;

    const Guid state = Create(edit, statesId, AnimationStateNodeKey);
    const nodegraph::Graph* pose = OwnedGraph(scene, state, AnimationGraphRole::State);
    REQUIRE(pose != nullptr && pose->nodes.Size() == 1);
    CHECK(pose->nodes[0].type == env.N(AnimationOutputNodeKey));

    const Guid junction = Create(edit, statesId, AnimationStateJunctionNodeKey);
    const nodegraph::Graph* condition = OwnedGraph(scene, junction, AnimationGraphRole::Condition);
    REQUIRE(condition != nullptr && condition->nodes.Size() == 1);
    CHECK(condition->nodes[0].type == env.N(AnimationConditionOutputNodeKey));

    // 별칭에는 하위 그래프가 없다.
    const usize graphs = scene.document.graphs.Size();
    (void)Create(edit, statesId, AnimationStateAliasNodeKey);
    CHECK(scene.document.graphs.Size() == graphs);
    nodegraph::GraphViolationList violations(env.Memory());
    CHECK(nodegraph::ValidateGraphDocument(scene.document, &edit.layout,
                                           env.documentNodes.Registry(), env.Memory(), violations));
}

// 전이 그래프는 쓸 때 만든다. 되돌리면 없어지고, 전이를 지우면 함께 지워진다.
TEST(AnimationMachineSchema_TransitionGraphIsMadeOnDemand) {
    ToolsEnv env;
    REQUIRE(env.ready);
    TwoStateDocument scene(env, BlendsWithGraph());
    EditScene edit(scene);
    REQUIRE(edit.ready);
    const Guid graph = scene.machine.graph;
    const Guid transition = Create(edit, graph, AnimationStateTransitionNodeKey);
    CHECK(OwnedGraph(scene, transition, AnimationGraphRole::Condition) != nullptr);
    CHECK(OwnedGraph(scene, transition, AnimationGraphRole::Transition) == nullptr);

    const auto append = [&](Guid node, nodegraph::GraphCommandList& list) noexcept {
        const nodegraph::GraphReadView view(scene.document, env.documentNodes.Registry());
        const auto made = AppendTransitionGraph(view, node, edit.ids, list);
        return made ? ErrorCode::None : made.Error();
    };
    const Guid go = scene.go.node;
    const usize graphs = scene.document.graphs.Size();
    nodegraph::GraphCommandList list(env.Memory());
    REQUIRE(append(go, list) == ErrorCode::None);
    auto patch = edit.mutator.Execute(TestSource, edit.mutator.Revision(), list);
    REQUIRE(patch);
    const nodegraph::Graph* made = OwnedGraph(scene, go, AnimationGraphRole::Transition);
    REQUIRE(made != nullptr && made->nodes.Size() == 3 && made->edges.IsEmpty());
    for (const StringView key : {AnimationOutputNodeKey, AnimationTransitionSourceNodeKey,
                                 AnimationTransitionTargetNodeKey}) {
        uint32 count = 0;
        for (const nodegraph::GraphNode& node : made->nodes) {
            count += node.type == env.N(key) ? 1 : 0;
        }

        CHECK(count == 1);
    }

    nodegraph::GraphViolationList violations(env.Memory());
    CHECK(nodegraph::ValidateGraphDocument(scene.document, &edit.layout,
                                           env.documentNodes.Registry(), env.Memory(), violations));

    // 이미 있거나 전이 노드가 아니다.
    nodegraph::GraphCommandList rejected(env.Memory());
    CHECK(append(go, rejected) == ErrorCode::AlreadyExists);
    CHECK(append(scene.idle.node, rejected) == ErrorCode::NotFound);
    CHECK(append(Guid{NodeIdHigh, 9000}, rejected) == ErrorCode::NotFound);
    CHECK(rejected.Size() == 0);

    REQUIRE(edit.mutator.Undo(TestSource, patch.Value()));
    CHECK(scene.document.graphs.Size() == graphs);
    CHECK(OwnedGraph(scene, go, AnimationGraphRole::Transition) == nullptr);
    REQUIRE(edit.mutator.Redo(TestSource, patch.Value()));
    CHECK(OwnedGraph(scene, go, AnimationGraphRole::Transition) != nullptr);

    nodegraph::GraphCommandList removal(env.Memory());
    REQUIRE(removal.RemoveNodes(graph, {&go, 1}));
    auto removed = edit.mutator.Execute(TestSource, edit.mutator.Revision(), removal);
    REQUIRE(removed);
    CHECK(scene.document.graphs.Size() == graphs - 1);
    REQUIRE(edit.mutator.Undo(TestSource, removed.Value()));
    CHECK(scene.document.graphs.Size() == graphs + 1);
}

// 두 상태의 pose는 지울 수 있고, 결과는 지울 수 없다.
TEST(AnimationMachineSchema_TransitionGraphNodes) {
    ToolsEnv env;
    REQUIRE(env.ready);
    TwoStateDocument scene(env, BlendsWithGraph());
    const auto graph = scene.AddEmptyTransitionGraph(scene.go.node);
    const Guid source =
        scene.AddTo(graph.graph, AnimationTransitionSourceNodeKey, scene.NoProperties());
    const Guid target =
        scene.AddTo(graph.graph, AnimationTransitionTargetNodeKey, scene.NoProperties());
    CHECK(Allows(CheckIn(scene, graph.graph, source, "Pose", graph.result, "Result"),
                 ConnectAction::Make));
    CHECK(Allows(CheckIn(scene, graph.graph, target, "Pose", graph.result, "Result"),
                 ConnectAction::Make));
    EditScene edit(scene);
    REQUIRE(edit.ready);
    const auto removes = [&](Guid node) noexcept {
        nodegraph::GraphCommandList list(env.Memory());
        CHECK(list.RemoveNodes(graph.graph, {&node, 1}));
        return edit.Execute(list);
    };
    CHECK(!removes(graph.result) && removes(source) && removes(target));
}

TEST(AnimationMachineSchema_UnknownRoleHasNoDefaultNodes) {
    ToolsEnv env;
    REQUIRE(env.ready);
    nodegraph::SeededGraphIdSource ids(TestIdSeed, GraphAssetId);
    nodegraph::GraphCommandList list(env.Memory());
    constexpr uint32 UnknownRole = 100;
    const auto made = env.documentNodes.Catalog().Schema().CreateDefaultNodes(
        nodegraph::GraphRole::DomainDefined, UnknownRole, MainGraphId, ids, list);
    CHECK(!made && made.Error() == ErrorCode::NotFound && list.Size() == 0);
}

TEST(AnimationMachineSchema_ConnectionTable) {
    ToolsEnv env;
    REQUIRE(env.ready);
    MachineDocument scene(env);
    const auto machine = scene.AddMachine("Main");
    const Guid graph = machine.graph;
    const Guid idle = scene.AddState(graph, "Idle").node;
    const Guid run = scene.AddState(graph, "Run").node;
    const Guid junction = scene.AddJunction(graph, "Split").node;
    const Guid alias = scene.AddAlias(graph, {});
    const Guid loose = scene.AddTransition(graph, {}, TestCondition::None).node;
    const Guid other = scene.AddTransition(graph, {}, TestCondition::None).node;
    const Guid entry = machine.result;

    // 전이와 입구의 출력은 상태에 잇는다.
    for (const Guid& target : {idle, junction, alias}) {
        CHECK(Allows(CheckIn(scene, graph, loose, "To", target, "In"), ConnectAction::Make));
        CHECK(Allows(CheckIn(scene, graph, entry, "Out", target, "In"), ConnectAction::Make));
        CHECK(Allows(CheckIn(scene, graph, target, "Out", loose, "From"), ConnectAction::Make));
    }

    // 상태끼리 이으면 전이가 사이에 들어간다.
    const Guid statelike[] = {idle, junction, alias};
    for (const Guid& from : statelike) {
        for (const Guid& to : statelike) {
            const auto check = CheckIn(scene, graph, from, "Out", to, "In");
            if (from == to) {
                CHECK(Denies(check, Code::StateToItself));
                continue;
            }

            CHECK(Allows(check, ConnectAction::MakeWithConversion));
            CHECK(check.verdict.conversionNodeType == env.N(AnimationStateTransitionNodeKey));
        }
    }

    CHECK(Denies(CheckIn(scene, graph, loose, "To", other, "From"), Code::TransitionToTransition));
    CHECK(Denies(CheckIn(scene, graph, loose, "To", loose, "From"), Code::TransitionToTransition));
    CHECK(Denies(CheckIn(scene, graph, entry, "Out", loose, "From"), Code::TransitionToTransition));

    // 이미 이은 것은 바꾼다. 상태로는 여럿이 들어온다.
    scene.ConnectIn(graph, idle, "Out", loose, "From");
    scene.ConnectIn(graph, loose, "To", run, "In");
    scene.ConnectIn(graph, entry, "Out", idle, "In");
    CHECK(Allows(CheckIn(scene, graph, run, "Out", loose, "From"),
                 ConnectAction::MakeReplacingInput));
    CHECK(
        Allows(CheckIn(scene, graph, loose, "To", idle, "In"), ConnectAction::MakeReplacingOutput));
    CHECK(
        Allows(CheckIn(scene, graph, entry, "Out", run, "In"), ConnectAction::MakeReplacingOutput));
    CHECK(Allows(CheckIn(scene, graph, other, "To", run, "In"), ConnectAction::Make));
    CHECK(Allows(CheckIn(scene, graph, idle, "Out", other, "From"), ConnectAction::Make));
    // 순환을 허용한다.
    scene.ConnectIn(graph, run, "Out", other, "From");
    CHECK(Allows(CheckIn(scene, graph, other, "To", idle, "In"), ConnectAction::Make));
}

TEST(AnimationMachineSchema_StructureDoesNotMixWithData) {
    ToolsEnv env;
    REQUIRE(env.ready);
    MachineDocument scene(env);
    // 문서의 불변식은 놓인 곳을 보지 않으므로 한 그래프에 두고 핀만 본다.
    const Guid state = scene.AddState(MainGraphId, "Idle").node;
    const Guid transition = scene.AddTransition(MainGraphId, {}, TestCondition::None).node;
    const Guid number = scene.Add("Animation.Constant.Float");
    const Guid sum = scene.Add("Animation.Add.Float");
    const Guid pose = scene.Add(AnimationReferencePoseNodeKey);
    const Guid output = scene.Add(AnimationOutputNodeKey);
    const Guid reroute = scene.Add(nodegraph::RerouteNodeTypeName);
    CHECK(Denies(Check(scene, number, "Value", state, "In"), Code::TypeMismatch));
    CHECK(Denies(Check(scene, pose, "Pose", transition, "From"), Code::TypeMismatch));
    CHECK(Denies(Check(scene, state, "Out", sum, "A"), Code::TypeMismatch));
    CHECK(Denies(Check(scene, transition, "To", output, "Result"), Code::TypeMismatch));
    CHECK(Denies(Check(scene, state, "Out", reroute, nodegraph::ReroutePinIn), Code::TypeMismatch));
    CHECK(Denies(Check(scene, reroute, nodegraph::ReroutePinOut, state, "In"), Code::TypeMismatch));
}

TEST(AnimationMachineSchema_ConnectingStatesMakesATransition) {
    ToolsEnv env;
    REQUIRE(env.ready);
    MachineDocument scene(env);
    const auto machine = scene.AddMachine("Main");
    const Guid idle = scene.AddState(machine.graph, "Idle").node;
    const Guid run = scene.AddState(machine.graph, "Run").node;
    EditScene edit(scene);
    REQUIRE(edit.ready);
    const usize graphs = scene.document.graphs.Size();
    nodegraph::GraphEdge edge;
    edge.fromNode = idle;
    edge.fromPin = env.N("Out");
    edge.toNode = run;
    edge.toPin = env.N("In");
    nodegraph::GraphCommandList list(env.Memory());
    REQUIRE(list.Connect(machine.graph, edge));
    auto patch = edit.mutator.Execute(TestSource, edit.mutator.Revision(), list);
    REQUIRE(patch);

    const auto findTransition = [&]() noexcept -> const nodegraph::GraphNode* {
        for (const nodegraph::GraphNode& node : scene.Find(machine.graph).nodes) {
            if (node.type == env.N(AnimationStateTransitionNodeKey)) {
                return &node;
            }
        }

        return nullptr;
    };
    const nodegraph::GraphNode* transition = findTransition();
    REQUIRE(transition != nullptr);
    CHECK(scene.Find(machine.graph).edges.Size() == 2);
    const nodegraph::Graph* condition =
        OwnedGraph(scene, transition->id, AnimationGraphRole::Condition);
    REQUIRE(condition != nullptr && condition->nodes.Size() == 1);
    // 새 전이는 자기 자신으로 갈 수 있다.
    auto reader = nodegraph::NodePropertyReader::Open(
        env.Memory(), transition->properties.bytes.View(),
        GeneratedType<AnimationStateTransitionProperties>::Schema());
    REQUIRE(reader);
    CHECK(reader.Value().ReadBool("allowSelf", false).Value());

    // 한 번에 되돌아가고, 다시 하면 같은 전이다.
    const Guid made = transition->id;
    REQUIRE(edit.mutator.Undo(TestSource, patch.Value()));
    CHECK(findTransition() == nullptr && scene.document.graphs.Size() == graphs);
    REQUIRE(edit.mutator.Redo(TestSource, patch.Value()));
    transition = findTransition();
    REQUIRE(transition != nullptr && transition->id == made);

    // 한쪽 상태를 지우면 전이와 조건도 지워진다.
    nodegraph::GraphCommandList removal(env.Memory());
    REQUIRE(removal.RemoveNodes(machine.graph, {&run, 1}));
    auto removed = edit.mutator.Execute(TestSource, edit.mutator.Revision(), removal);
    REQUIRE(removed);
    CHECK(findTransition() == nullptr && scene.Find(machine.graph).edges.IsEmpty());
    // 전이의 조건과 지운 상태의 그래프가 없어졌다.
    CHECK(scene.document.graphs.Size() == graphs - 1);
    REQUIRE(edit.mutator.Undo(TestSource, removed.Value()));
    CHECK(findTransition() != nullptr && scene.document.graphs.Size() == graphs + 1);
}

TEST(AnimationMachineSchema_BuiltInNodesStay) {
    ToolsEnv env;
    REQUIRE(env.ready);
    MachineDocument scene(env);
    const auto machine = scene.AddMachine("Main");
    const auto state = scene.AddState(machine.graph, "Idle");
    const auto transition = scene.AddTransition(machine.graph, {}, TestCondition::None);
    const Guid output = scene.Add(AnimationOutputNodeKey);
    EditScene edit(scene);
    REQUIRE(edit.ready);
    struct Case {
        Guid graph;
        Guid node;
    };

    const Case cases[] = {
        {MainGraphId, output},
        {machine.graph, machine.result},
        {state.graph, state.result},
        {transition.graph, transition.result},
    };
    for (const Case& each : cases) {
        nodegraph::GraphCommandList list(env.Memory());
        REQUIRE(list.RemoveNodes(each.graph, {&each.node, 1}));
        CHECK(!edit.Execute(list));
    }

    // 주인을 지우면 함께 지워진다.
    nodegraph::GraphCommandList list(env.Memory());
    REQUIRE(list.RemoveNodes(MainGraphId, {&machine.node, 1}));
    CHECK(edit.Execute(list));
    CHECK(scene.document.graphs.Size() == 1);
}

TEST(AnimationMachineSchema_Placement) {
    ToolsEnv env;
    REQUIRE(env.ready);
    AnimationNodeType inputsOnly = SumNode();
    inputsOnly.placement = AnimationNodePlacement::PoseInputs;
    REQUIRE(env.nodes.Register(inputsOnly, ModuleLease()));
    REQUIRE(env.documentNodes.Update());
    const AnimationGraphSchema& schema = env.documentNodes.Catalog().Schema();
    struct Case {
        StringView key;
        bool pose;
        bool machine;
        bool condition;
        bool transition;
    };

    const Case cases[] = {
        {AnimationReferencePoseNodeKey, true, false, false, true},
        {AnimationSavePoseNodeKey, true, false, false, true},
        {AnimationUsePoseNodeKey, true, false, false, true},
        {AnimationOutputNodeKey, true, false, false, true},
        {AnimationCallGraphNodeKey, true, false, false, true},
        {AnimationLayerNodeKey, true, false, false, true},
        {AnimationStateMachineNodeKey, true, false, false, false},
        {"Animation.Add.Float", true, false, true, true},
        {"Animation.Constant.Bool", true, false, true, true},
        {"Animation.Parameter.Float", true, false, true, true},
        {AnimationSyncBetweenMarkersNodeKey, true, false, true, true},
        {AnimationSyncMarkerPassedNodeKey, true, false, true, true},
        {AnimationSyncMarkerTimeNodeKey, true, false, true, true},
        {SumNodeKey, true, false, false, true},
        {AnimationStateNodeKey, false, true, false, false},
        {AnimationStateJunctionNodeKey, false, true, false, false},
        {AnimationStateAliasNodeKey, false, true, false, false},
        {AnimationStateEntryNodeKey, false, true, false, false},
        {AnimationStateTransitionNodeKey, false, true, false, false},
        {AnimationConditionOutputNodeKey, false, false, true, false},
        {AnimationTransitionRequestedNodeKey, false, false, true, false},
        {AnimationTransitionSourceNodeKey, false, false, false, true},
        {AnimationTransitionTargetNodeKey, false, false, false, true},
        {AnimationTransitionAlphaNodeKey, false, false, false, true},
        {nodegraph::RerouteNodeTypeName, true, false, true, true},
        {nodegraph::CollapsedNodeTypeName, true, false, true, true},
    };
    nodegraph::Graph graph(env.Memory());
    const auto allows = [&](AnimationGraphRole role, StringView key) noexcept {
        graph.role = role == AnimationGraphRole::Main ? nodegraph::GraphRole::Main
                                                      : nodegraph::GraphRole::DomainDefined;
        graph.domainRole = static_cast<uint32>(role);
        return schema.CanPlaceNode(graph, TypeOf(env, key).descriptor);
    };
    for (const Case& each : cases) {
        CHECK(allows(AnimationGraphRole::Main, each.key) == each.pose);
        CHECK(allows(AnimationGraphRole::State, each.key) == each.pose);
        CHECK(allows(AnimationGraphRole::StateMachine, each.key) == each.machine);
        CHECK(allows(AnimationGraphRole::Condition, each.key) == each.condition);
        CHECK(allows(AnimationGraphRole::Transition, each.key) == each.transition);
    }

    // 입력 pose는 부르는 쪽이 주므로 주 그래프에만 둔다.
    for (const AnimationGraphRole role :
         {AnimationGraphRole::Main, AnimationGraphRole::State, AnimationGraphRole::StateMachine,
          AnimationGraphRole::Condition, AnimationGraphRole::Transition}) {
        CHECK(allows(role, AnimationInputPoseNodeKey) == (role == AnimationGraphRole::Main));
    }

    // 모르는 역할에는 아무것도 두지 못한다.
    CHECK(!allows(static_cast<AnimationGraphRole>(100), "Animation.Add.Float"));
}

TEST(AnimationMachineSchema_CommandsFollowThePlacement) {
    ToolsEnv env;
    REQUIRE(env.ready);
    MachineDocument scene(env);
    const auto machine = scene.AddMachine("Main");
    EditScene edit(scene);
    REQUIRE(edit.ready);
    const auto adds = [&](Guid graph, StringView type) noexcept {
        nodegraph::GraphNode node(env.Memory());
        node.id = Guid{NodeIdHigh, 1000};
        node.type = env.N(type);
        node.typeSchemaVersion = 1;
        nodegraph::NodeLayout layout(env.Memory());
        layout.node = node.id;
        nodegraph::GraphCommandList list(env.Memory());
        CHECK(list.AddNode(graph, node, layout));
        return edit.Execute(list);
    };
    CHECK(!adds(machine.graph, AnimationReferencePoseNodeKey));
    CHECK(!adds(machine.graph, nodegraph::RerouteNodeTypeName));
    CHECK(!adds(MainGraphId, AnimationConditionOutputNodeKey));
    CHECK(adds(MainGraphId, AnimationReferencePoseNodeKey));
}

TEST(AnimationMachineSchema_NewNames) {
    ToolsEnv env;
    REQUIRE(env.ready);
    MachineDocument scene(env);
    const auto add = [&](Guid graph, StringView type) noexcept {
        return scene.AddTo(graph, type, NewProperties(scene, type, true));
    };
    CHECK(TitleIs(scene, add(MainGraphId, AnimationStateMachineNodeKey), "StateMachine"));
    CHECK(TitleIs(scene, add(MainGraphId, AnimationStateMachineNodeKey), "StateMachine_1"));
    const auto machine = scene.AddMachine("Main");
    CHECK(TitleIs(scene, add(machine.graph, AnimationStateNodeKey), "State"));
    CHECK(TitleIs(scene, add(machine.graph, AnimationStateNodeKey), "State_1"));
    // 상태와 분기점은 이름을 함께 쓴다. 상태 기계의 이름과는 겹쳐도 된다.
    (void)scene.AddState(machine.graph, "Junction");
    CHECK(TitleIs(scene, add(machine.graph, AnimationStateJunctionNodeKey), "Junction_1"));
    // 저장한 자세의 이름은 따로 센다.
    (void)scene.AddState(machine.graph, "Pose");
    CHECK(TitleIs(scene, add(MainGraphId, AnimationSavePoseNodeKey), "Save Pose 'Pose'"));
    // 문서에 넣지 않는 시험 노드에는 이름을 주지 않는다.
    CHECK(TitleIs(scene,
                  scene.AddTo(machine.graph, AnimationStateNodeKey,
                              NewProperties(scene, AnimationStateNodeKey, false)),
                  ""));
}

TEST(AnimationMachineSchema_BuiltInTitles) {
    ToolsEnv env;
    REQUIRE(env.ready);
    MachineDocument scene(env);
    const auto machine = scene.AddMachine("Locomotion");
    const auto state = scene.AddState(machine.graph, "Idle");
    const auto transition = scene.AddTransition(machine.graph, {}, TestCondition::None);
    CHECK(TitleIs(scene, machine.node, "Locomotion"));
    CHECK(TitleIs(scene, machine.result, "Entry"));
    CHECK(TitleIs(scene, state.node, "Idle"));
    CHECK(TitleIs(scene, transition.result, "Result"));
    CHECK(!TitleIs(scene, state.result, ""));
    // 이름이 없으면 종류의 메뉴 이름을 보인다.
    CHECK(TitleIs(scene, scene.AddAlias(machine.graph, {}), ""));
    CHECK(TitleIs(scene, transition.node, ""));
}

// 붙여넣은 별칭이 가리키는 상태다.
struct AliasPaste {
    explicit AliasPaste(MachineDocument& source) noexcept
        : scene(source), states(source.env.Memory()) {
    }

    bool Paste(Guid alias, Span<const nodegraph::GraphIdMapping> ids) noexcept {
        ToolsEnv& env = scene.env;
        CHECK(nodegraph::CanonicalizeGraphDocument(scene.document, nullptr, env.assets.names,
                                                   env.Memory()));
        const nodegraph::GraphReadView view(scene.document, env.documentNodes.Registry());
        const nodegraph::GraphNode& node = scene.Node(alias);
        nodegraph::PropertyRecord properties(env.Memory());
        if (!properties.bytes.TryAppend(node.properties.bytes.View()) ||
            !env.documentNodes.Catalog().Schema().RemapNodeReferences(view, node, ids,
                                                                      properties)) {
            return false;
        }

        states.Clear();
        auto reader = nodegraph::NodePropertyReader::Open(
            env.Memory(), properties.bytes.View(),
            GeneratedType<AnimationStateAliasProperties>::Schema());
        if (!reader || !reader.Value().ReadGuidArray("states", states)) {
            return false;
        }

        auto all = reader.Value().ReadBool("allStates", false);
        allStates = all && all.Value();
        return true;
    }

    MachineDocument& scene;
    Array<Guid> states;
    bool allStates = false;
};

TEST(AnimationMachineSchema_PastedAliasFollowsTheStates) {
    ToolsEnv env;
    REQUIRE(env.ready);
    MachineDocument scene(env);
    const auto machine = scene.AddMachine("Main");
    const Guid idle = scene.AddState(machine.graph, "Idle").node;
    const Guid run = scene.AddState(machine.graph, "Run").node;
    const Guid junction = scene.AddJunction(machine.graph, "Split").node;
    const Guid gone{NodeIdHigh, 5000};
    // 상태가 아닌 노드다.
    const Guid entry = machine.result;
    const Guid targets[] = {run, gone, idle, entry, junction};
    const Guid alias = scene.AddAlias(machine.graph, targets, true);
    AliasPaste paste(scene);

    // run은 함께 붙였고, idle과 junction은 문서에 남아 있다. 차례를 지킨다.
    const Guid pasted{NodeIdHigh, 6000};
    const nodegraph::GraphIdMapping ids[] = {{run, pasted}};
    REQUIRE(paste.Paste(alias, ids));
    REQUIRE(paste.states.Size() == 3);
    CHECK(paste.states[0] == pasted && paste.states[1] == idle && paste.states[2] == junction);
    CHECK(paste.allStates);

    // 함께 붙인 상태가 없다.
    REQUIRE(paste.Paste(alias, {}));
    CHECK(paste.states.Size() == 3 && paste.states[0] == run);
}

TEST(AnimationMachineSchema_OtherNodesKeepTheirProperties) {
    ToolsEnv env;
    REQUIRE(env.ready);
    MachineDocument scene(env);
    const auto machine = scene.AddMachine("Main");
    CHECK(nodegraph::CanonicalizeGraphDocument(scene.document, nullptr, env.assets.names,
                                               env.Memory()));
    const nodegraph::GraphReadView view(scene.document, env.documentNodes.Registry());
    const nodegraph::GraphNode& node = scene.Node(machine.node);
    nodegraph::PropertyRecord properties(env.Memory());
    REQUIRE(properties.bytes.TryAppend(node.properties.bytes.View()));
    REQUIRE(env.documentNodes.Catalog().Schema().RemapNodeReferences(view, node, {}, properties));
    REQUIRE(properties.bytes.Size() == node.properties.bytes.Size());
    for (usize index = 0; index < properties.bytes.Size(); ++index) {
        CHECK(properties.bytes[index] == node.properties.bytes[index]);
    }
}

} // namespace animation_machine_schema_tests
