#include "AnimationMachineDocumentScene.h"

#include <AnimationGraph/AnimationProgramLimits.h>
#include <AnimationGraph/Nodes/AnimationStateValueProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationStateValueProperties.h>
#include <AnimationGraph/Nodes/AnimationTransitionRequestedProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationTransitionRequestedProperties.h>
#include <AnimationGraph/Nodes/AnimationTwoWayBlendProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationTwoWayBlendProperties.h>
#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/PlatformMath.h>
#include <Serialization/Archive.h>
#include <Serialization/Record.h>

// 상태 기계의 오류마다 그 코드만 나오는 문서 하나다. 진단이 가리키는 그래프도 본다
// (Docs/Design/AnimationGraph 16.5절). 경고는 AnimationMachineWarningTests.cpp에 있다.
namespace animation_machine_diagnostic_tests {

using namespace animation_graph_tools_test;

// allStates의 자리에 다른 종류의 값이 든 별칭의 속성이다.
Array<uint8> UnreadableAlias(Allocator& allocator) noexcept {
    const TypeSchema& schema = GeneratedType<AnimationStateAliasProperties>::Schema();
    const FieldSchema* allStates = nullptr;
    for (const FieldSchema& field : schema.fields) {
        if (StringView(field.name.Data(), field.name.Size()) == "allStates") {
            allStates = &field;
        }
    }

    ArchiveWriter writer(allocator);
    auto record = RecordWriter::Begin(writer, schema.id, schema.version);
    if (allStates == nullptr || !record || !record.Value().BeginField(allStates->id) ||
        !writer.WriteGuid(Guid{1, 1}) || !record.Value().EndField(WireType::Guid) ||
        !record.Value().End()) {
        platform::Fatal("Animation graph test alias was not written");
    }

    return writer.TakeBytes();
}

Array<uint8> StateNameOf(MachineDocument& scene, StringView name) noexcept {
    AnimationStateProperties properties;
    properties.name = scene.env.N(name);
    return scene.env.Save(properties);
}

TEST(AnimationMachineDiagnostics_MissingSubgraphs) {
    ToolsEnv env;
    REQUIRE(env.ready);
    {
        MachineDocument scene(env);
        AnimationStateMachineProperties properties;
        properties.name = env.N("Main");
        const Guid machine = scene.Add(AnimationStateMachineNodeKey, env.Save(properties));
        scene.Show(machine);
        CHECK(scene.FailsOnlyWith(Code::MissingSubgraph, machine));
    }

    {
        TwoStateDocument scene(env);
        const Guid graph = scene.machine.graph;
        const Guid state = scene.AddTo(graph, AnimationStateNodeKey, StateNameOf(scene, "Lost"));
        CHECK(scene.FailsOnlyWith(Code::MissingSubgraph, state, graph));
    }

    {
        TwoStateDocument scene(env);
        const Guid graph = scene.machine.graph;
        AnimationStateJunctionProperties properties;
        properties.name = env.N("Split");
        const Guid junction =
            scene.AddTo(graph, AnimationStateJunctionNodeKey, env.Save(properties));
        CHECK(scene.FailsOnlyWith(Code::MissingSubgraph, junction, graph));
    }

    TwoStateDocument scene(env);
    const Guid graph = scene.machine.graph;
    const Guid transition = scene.AddTo(graph, AnimationStateTransitionNodeKey,
                                        env.Save(AnimationStateTransitionProperties()));
    scene.ConnectIn(graph, scene.run.node, "Out", transition, "From");
    scene.ConnectIn(graph, transition, "To", scene.idle.node, "In");
    CHECK(scene.FailsOnlyWith(Code::MissingSubgraph, transition, graph));
}

TEST(AnimationMachineDiagnostics_Names) {
    ToolsEnv env;
    REQUIRE(env.ready);
    {
        MachineDocument scene(env);
        const auto machine = scene.AddMachine("");
        scene.Enter(machine, scene.AddState(machine.graph, "Idle").node);
        scene.Show(machine.node);
        CHECK(scene.FailsOnlyWith(Code::EmptyName, machine.node));
    }

    {
        TwoStateDocument scene(env);
        const auto state = scene.AddState(scene.machine.graph, "");
        CHECK(scene.FailsOnlyWith(Code::EmptyName, state.node, scene.machine.graph));
    }

    {
        TwoStateDocument scene(env);
        const auto junction = scene.AddJunction(scene.machine.graph, "");
        CHECK(scene.FailsOnlyWith(Code::EmptyName, junction.node, scene.machine.graph));
    }

    {
        // 이름은 대소문자를 가리지 않고, 상태와 분기점이 함께 쓴다.
        TwoStateDocument scene(env);
        const auto junction = scene.AddJunction(scene.machine.graph, "idle");
        const Guid graph = scene.machine.graph;
        CHECK(scene.FailsOnlyAt(Code::DuplicateName,
                                {{scene.idle.node, graph}, {junction.node, graph}}));
    }

    // 상태 기계의 이름은 문서 전체에서 하나다.
    TwoStateDocument scene(env);
    const auto outer = scene.AddEmptyState(scene.machine.graph, "Outer");
    const auto inner = scene.AddMachine("main", outer.graph);
    scene.Enter(inner, scene.AddState(inner.graph, "Idle").node);
    scene.ConnectIn(outer.graph, inner.node, "Pose", outer.result, "Result");
    CHECK(
        scene.FailsOnlyAt(Code::DuplicateName, {{scene.machine.node}, {inner.node, outer.graph}}));
}

TEST(AnimationMachineDiagnostics_StatesAndEntry) {
    ToolsEnv env;
    REQUIRE(env.ready);
    {
        MachineDocument scene(env);
        const auto machine = scene.AddMachine("Main");
        scene.Show(machine.node);
        CHECK(scene.FailsOnlyWith(Code::MissingState, machine.node));
        // 분기점은 상태가 아니다.
        scene.Enter(machine, scene.AddJunction(machine.graph, "Split").node);
        CHECK(scene.FailsOnlyWith(Code::MissingState, machine.node));
    }

    MachineDocument scene(env);
    const auto machine = scene.AddMachine("Main");
    scene.Show(machine.node);
    const auto idle = scene.AddState(machine.graph, "Idle");
    const auto run = scene.AddState(machine.graph, "Run");
    CHECK(scene.FailsOnlyWith(Code::EntryNotConnected, machine.result, machine.graph));
    scene.Enter(machine, scene.AddAlias(machine.graph, {&idle.node, 1}));
    CHECK(scene.FailsOnlyWith(Code::EntryNotConnected, machine.result, machine.graph));
    scene.Find(machine.graph).edges.Clear();
    scene.Enter(machine, idle.node);
    scene.Enter(machine, run.node);
    CHECK(scene.FailsOnlyWith(Code::EntryNotConnected, machine.result, machine.graph));
}

TEST(AnimationMachineDiagnostics_TransitionEnds) {
    ToolsEnv env;
    REQUIRE(env.ready);
    const AnimationStateTransitionProperties properties;
    for (const bool leaves : {false, true}) {
        TwoStateDocument scene(env);
        const Guid graph = scene.machine.graph;
        const auto half = scene.AddTransition(graph, properties, TestCondition::AlwaysFalse);
        if (leaves) {
            scene.ConnectIn(graph, scene.run.node, "Out", half.node, "From");
        } else {
            scene.ConnectIn(graph, half.node, "To", scene.run.node, "In");
        }

        CHECK(scene.FailsOnlyWith(Code::TransitionNotConnected, half.node, graph));
    }

    {
        TwoStateDocument scene(env);
        const Guid graph = scene.machine.graph;
        scene.ConnectIn(graph, scene.go.node, "To", scene.idle.node, "In");
        CHECK(scene.FailsOnlyWith(Code::TransitionNotConnected, scene.go.node, graph));
    }

    // 끈 전이에 이은 것은 이어지지 않은 것이다. 편집기는 막지만 고친 문서에는 있을 수 있다.
    AnimationStateTransitionProperties off;
    off.disabled = true;
    {
        TwoStateDocument scene(env);
        const Guid graph = scene.machine.graph;
        const auto skipped = scene.AddTransition(graph, off, TestCondition::None);
        const auto half = scene.AddTransition(graph, properties, TestCondition::AlwaysFalse);
        scene.ConnectIn(graph, scene.run.node, "Out", half.node, "From");
        scene.ConnectIn(graph, half.node, "To", skipped.node, "From");
        CHECK(scene.FailsOnlyWith(Code::TransitionNotConnected, half.node, graph));
    }

    {
        MachineDocument scene(env);
        const auto machine = scene.AddMachine("Main");
        scene.Show(machine.node);
        const auto idle = scene.AddState(machine.graph, "Idle");
        const auto skipped = scene.AddTransition(machine.graph, off, TestCondition::None);
        scene.ConnectIn(machine.graph, machine.result, "Out", skipped.node, "From");
        scene.ConnectIn(machine.graph, skipped.node, "To", idle.node, "In");
        CHECK(scene.FailsOnlyWith(Code::EntryNotConnected, machine.result, machine.graph));
    }

    // 상태를 전이 없이 바로 이었다.
    TwoStateDocument scene(env);
    const Guid graph = scene.machine.graph;
    scene.ConnectIn(graph, scene.run.node, "Out", scene.idle.node, "In");
    CHECK(scene.FailsOnlyWith(Code::TypeMismatch, scene.idle.node, graph));
}

TEST(AnimationMachineDiagnostics_Aliases) {
    ToolsEnv env;
    REQUIRE(env.ready);
    for (const bool allStates : {false, true}) {
        TwoStateDocument scene(env);
        const Guid graph = scene.machine.graph;
        const Guid states[] = {scene.idle.node, scene.run.node};
        const Guid alias = scene.AddAlias(graph, states, allStates);
        const auto back = scene.Go(graph, scene.run.node, alias);
        CHECK(scene.FailsOnlyWith(Code::AliasNotSingle, back.node, graph));
    }

    // 모든 상태를 가리키는 별칭은 상태가 하나뿐이어도 목적지가 될 수 없다.
    {
        MachineDocument scene(env);
        const auto machine = scene.AddMachine("Main");
        const auto idle = scene.AddState(machine.graph, "Idle");
        const Guid alias = scene.AddAlias(machine.graph, {}, true);
        const auto back = scene.Go(machine.graph, idle.node, alias);
        scene.Enter(machine, idle.node);
        scene.Show(machine.node);
        CHECK(scene.FailsOnlyWith(Code::AliasNotSingle, back.node, machine.graph));
    }

    // 빈 별칭은 경고도 함께 나온다.
    TwoStateDocument scene(env);
    const Guid graph = scene.machine.graph;
    const Guid alias = scene.AddAlias(graph, {});
    const auto back = scene.Go(graph, scene.run.node, alias);
    CHECK(!scene.Compile());
    REQUIRE(scene.diagnostics.items.Size() == 2);
    CHECK(scene.diagnostics.items[0].code == static_cast<uint32>(Code::AliasIncomplete));
    CHECK(scene.diagnostics.items[0].node == alias);
    CHECK(scene.diagnostics.items[1].code == static_cast<uint32>(Code::AliasNotSingle));
    CHECK(scene.diagnostics.items[1].node == back.node);
}

// 읽지 못한 별칭은 그 별칭만 알린다. 거기에 이은 전이는 따로 알리지 않는다.
TEST(AnimationMachineDiagnostics_UnreadableAlias) {
    ToolsEnv env;
    REQUIRE(env.ready);
    for (const bool leaves : {false, true}) {
        TwoStateDocument scene(env);
        const Guid graph = scene.machine.graph;
        const Guid alias =
            scene.AddTo(graph, AnimationStateAliasNodeKey, UnreadableAlias(env.Memory()));
        if (leaves) {
            (void)scene.Go(graph, alias, scene.idle.node);
        }

        CHECK(scene.FailsOnlyWith(Code::InvalidProperties, alias, graph));
    }

    // 입구도 끝이 없다고 따로 알리지 않는다.
    MachineDocument scene(env);
    const auto machine = scene.AddMachine("Main");
    scene.Show(machine.node);
    (void)scene.AddState(machine.graph, "Idle");
    const Guid alias =
        scene.AddTo(machine.graph, AnimationStateAliasNodeKey, UnreadableAlias(env.Memory()));
    scene.Enter(machine, alias);
    CHECK(scene.FailsOnlyWith(Code::InvalidProperties, alias, machine.graph));
}

// 별칭의 전이는 가리키는 상태마다 목록에 들어간다. 목록이 너무 길면 만들지 않는다.
TEST(AnimationMachineDiagnostics_TooManyOutgoing) {
    constexpr uint32 StateCount = 520;
    static_assert(static_cast<uint64>(StateCount) * StateCount > AnimationMaxRequiredCommands);
    ToolsEnv env;
    REQUIRE(env.ready);
    MachineDocument scene(env);
    const auto machine = scene.AddMachine("Main");
    Array<Guid> states(env.Memory());
    for (uint32 index = 0; index < StateCount; ++index) {
        StringBuilder<> name(env.Memory());
        REQUIRE(name.TryAppendFormat("State{0}", index));
        REQUIRE(states.TryPushBack(scene.AddState(machine.graph, name.View()).node));
    }

    const Guid alias = scene.AddAlias(machine.graph, {}, true);
    for (const Guid& state : states) {
        (void)scene.Go(machine.graph, alias, state);
    }

    scene.Enter(machine, states[0]);
    scene.Show(machine.node);
    CHECK(scene.FailsOnlyWith(Code::ProgramTooLarge, machine.node));
}

TEST(AnimationMachineDiagnostics_AutomaticFromAJunction) {
    ToolsEnv env;
    REQUIRE(env.ready);
    AnimationStateTransitionProperties automatic;
    automatic.automatic = true;
    for (const bool throughAlias : {false, true}) {
        TwoStateDocument scene(env);
        const Guid graph = scene.machine.graph;
        const auto junction = scene.AddJunction(graph, "Split");
        const Guid both[] = {scene.idle.node, junction.node};
        const Guid from = throughAlias ? scene.AddAlias(graph, both) : junction.node;
        const auto leave = scene.Go(graph, from, scene.run.node, automatic, TestCondition::None);
        CHECK(scene.FailsOnlyWith(Code::AutomaticFromJunction, leave.node, graph));
    }
}

TEST(AnimationMachineDiagnostics_SavedPoseOfAnotherState) {
    ToolsEnv env;
    REQUIRE(env.ready);
    const auto save = [&](TwoStateDocument& scene) noexcept {
        const Guid graph = scene.idle.graph;
        const Guid node = scene.AddTo(graph, AnimationSavePoseNodeKey, env.SavedPoseName("Local"));
        scene.ConnectIn(graph,
                        scene.AddTo(graph, AnimationReferencePoseNodeKey, scene.NoProperties()),
                        "Pose", node, "Pose");
    };
    {
        TwoStateDocument scene(env);
        save(scene);
        const auto other = scene.AddEmptyState(scene.machine.graph, "Other");
        const Guid use =
            scene.AddTo(other.graph, AnimationUsePoseNodeKey, env.SavedPoseName("Local"));
        scene.ConnectIn(other.graph, use, "Pose", other.result, "Result");
        CHECK(scene.FailsOnlyWith(Code::SavedPoseOutOfReach, use, other.graph));
    }

    // 바깥에서 안쪽 것을 읽는 것도 같다.
    TwoStateDocument scene(env);
    save(scene);
    const Guid use = scene.Add(AnimationUsePoseNodeKey, env.SavedPoseName("Local"));
    const Guid blend = scene.Add(AnimationTwoWayBlendNodeKey);
    scene.Main().edges.Clear();
    scene.Connect(scene.machine.node, "Pose", blend, "A");
    scene.Connect(use, "Pose", blend, "B");
    for (const nodegraph::GraphNode& node : scene.Main().nodes) {
        if (node.type == env.N(AnimationOutputNodeKey)) {
            scene.Connect(blend, "Pose", node.id, "Result");
            break;
        }
    }

    CHECK(scene.FailsOnlyWith(Code::SavedPoseOutOfReach, use));
}

TEST(AnimationMachineDiagnostics_StateValues) {
    ToolsEnv env;
    REQUIRE(env.ready);
    struct Case {
        StringView machine;
        StringView state;
        Code code;
    };

    const Case cases[] = {
        {"Missing", "", Code::UnknownStateMachine},
        {"", "Missing", Code::UnknownState},
        {"Main", "Missing", Code::UnknownState},
        // 분기점에는 머무르지 않는다.
        {"Main", "Split", Code::UnknownState},
    };
    for (const Case& each : cases) {
        TwoStateDocument scene(env, {}, TestCondition::None);
        const Guid graph = scene.machine.graph;
        const auto split = scene.AddJunction(graph, "Split");
        (void)scene.Go(graph, scene.idle.node, split.node);
        (void)scene.Go(graph, split.node, scene.run.node);
        AnimationStateValueProperties properties;
        properties.machine = env.N(each.machine);
        properties.state = env.N(each.state);
        const Guid value =
            scene.AddTo(scene.go.graph, AnimationStateWeightNodeKey, env.Save(properties));
        const Guid less = scene.AddTo(scene.go.graph, "Animation.Less.Float", scene.NoProperties());
        scene.ConnectIn(scene.go.graph, value, "Value", less, "A");
        scene.ConnectIn(scene.go.graph, less, "Result", scene.go.result, "Result");
        CHECK(scene.FailsOnlyWith(each.code, value, scene.go.graph));
    }

    // 조건 밖에서는 상태 기계를 비울 수 없다.
    GraphScene scene(env);
    const Guid value =
        scene.Add(AnimationStateWeightNodeKey, env.Save(AnimationStateValueProperties()));
    scene.AddWeightOutput(value, "Value");
    CHECK(scene.FailsOnlyWith(Code::UnknownStateMachine, value));
}

TEST(AnimationMachineDiagnostics_TransitionRequestName) {
    ToolsEnv env;
    REQUIRE(env.ready);
    for (const StringView name : {StringView("Go"), StringView("")}) {
        TwoStateDocument scene(env, {}, TestCondition::None);
        AnimationTransitionRequestedProperties properties;
        if (!name.IsEmpty()) {
            properties.name = env.N(name);
        }

        const Guid requested =
            scene.AddTo(scene.go.graph, AnimationTransitionRequestedNodeKey, env.Save(properties));
        scene.ConnectIn(scene.go.graph, requested, "Value", scene.go.result, "Result");
        if (name.IsEmpty()) {
            CHECK(scene.FailsOnlyWith(Code::EmptyName, requested, scene.go.graph));
        } else {
            CHECK(scene.Compile());
        }
    }
}

TEST(AnimationMachineDiagnostics_ResultsOfSubgraphs) {
    ToolsEnv env;
    REQUIRE(env.ready);
    const auto strip = [](MachineDocument& scene, Guid id) noexcept {
        scene.Find(id).nodes.Clear();
        scene.Find(id).edges.Clear();
    };
    {
        MachineDocument scene(env);
        const auto machine = scene.AddMachine("Main");
        scene.Show(machine.node);
        strip(scene, machine.graph);
        CHECK(scene.FailsOnlyWith(Code::MissingOutput, Guid{}, machine.graph));
    }

    for (const bool condition : {false, true}) {
        TwoStateDocument scene(env);
        const auto& owner = condition ? scene.go : scene.run;
        strip(scene, owner.graph);
        CHECK(scene.FailsOnlyWith(Code::MissingOutput, Guid{}, owner.graph));
    }

    const AnimationGraphRole roles[] = {
        AnimationGraphRole::StateMachine,
        AnimationGraphRole::State,
        AnimationGraphRole::Condition,
    };
    for (const AnimationGraphRole role : roles) {
        TwoStateDocument scene(env);
        const auto& owner = role == AnimationGraphRole::StateMachine ? scene.machine
                            : role == AnimationGraphRole::State      ? scene.run
                                                                     : scene.go;
        const Guid second =
            scene.AddTo(owner.graph, MachineDocument::ResultKeyOf(role), scene.NoProperties());
        CHECK(scene.FailsOnlyAt(Code::DuplicateOutput,
                                {{owner.result, owner.graph}, {second, owner.graph}}));
    }

    // 자세가 없는 상태는 그 그래프의 Output이 알린다.
    TwoStateDocument scene(env);
    const auto empty = scene.AddEmptyState(scene.machine.graph, "Empty");
    CHECK(scene.FailsOnlyWith(Code::MissingPoseInput, empty.result, empty.graph));
}

TEST(AnimationMachineDiagnostics_NodesInTheWrongGraph) {
    ToolsEnv env;
    REQUIRE(env.ready);
    for (const StringView type : {AnimationReferencePoseNodeKey, nodegraph::RerouteNodeTypeName}) {
        TwoStateDocument scene(env);
        const Guid node = scene.AddTo(scene.machine.graph, type, scene.NoProperties());
        CHECK(scene.FailsOnlyWith(Code::NodeNotAllowed, node, scene.machine.graph));
    }

    {
        TwoStateDocument scene(env);
        const auto empty = scene.AddEmptyState(scene.machine.graph, "Empty");
        const Guid state =
            scene.AddTo(empty.graph, AnimationStateNodeKey, StateNameOf(scene, "Inside"));
        scene.ConnectIn(empty.graph, state, "Out", empty.result, "Result");
        CHECK(scene.FailsOnlyWith(Code::NodeNotAllowed, state, empty.graph));
    }

    // 조건에는 자세가 없다.
    TwoStateDocument scene(env, {}, TestCondition::None);
    const Guid pose =
        scene.AddTo(scene.go.graph, AnimationReferencePoseNodeKey, scene.NoProperties());
    scene.ConnectIn(scene.go.graph, pose, "Pose", scene.go.result, "Result");
    CHECK(scene.FailsOnlyWith(Code::NodeNotAllowed, pose, scene.go.graph));
}

// 전이 그래프의 오류는 상태의 그래프와 같은 코드로 그 그래프에 알린다.
TEST(AnimationMachineDiagnostics_TransitionGraphs) {
    ToolsEnv env;
    REQUIRE(env.ready);
    {
        TwoStateDocument scene(env, BlendsWithGraph());
        CHECK(scene.FailsOnlyWith(Code::MissingSubgraph, scene.go.node, scene.machine.graph));
        const auto graph = scene.AddEmptyTransitionGraph(scene.go.node);
        CHECK(scene.FailsOnlyWith(Code::MissingPoseInput, graph.result, graph.graph));
        scene.Find(graph.graph).nodes.Clear();
        CHECK(scene.FailsOnlyWith(Code::MissingOutput, Guid{}, graph.graph));
    }

    {
        TwoStateDocument scene(env, BlendsWithGraph());
        const auto graph = scene.AddCrossfade(scene.go.node);
        const Guid second = scene.AddTo(graph.graph, AnimationOutputNodeKey, scene.NoProperties());
        CHECK(scene.FailsOnlyAt(Code::DuplicateOutput,
                                {{graph.result, graph.graph}, {second, graph.graph}}));
    }

    {
        // 상태 기계는 놓을 수 없다.
        TwoStateDocument scene(env, BlendsWithGraph());
        const auto graph = scene.AddEmptyTransitionGraph(scene.go.node);
        const auto inner = scene.AddMachine("Inner", graph.graph);
        scene.Enter(inner, scene.AddState(inner.graph, "Idle").node);
        scene.ConnectIn(graph.graph, inner.node, "Pose", graph.result, "Result");
        CHECK(scene.FailsOnlyWith(Code::NodeNotAllowed, inner.node, graph.graph));
    }

    {
        // 전이 그래프의 노드는 상태에 놓을 수 없다.
        TwoStateDocument scene(env);
        const auto state = scene.AddEmptyState(scene.machine.graph, "Other");
        const Guid source = scene.ShowIn(state, AnimationTransitionSourceNodeKey);
        CHECK(scene.FailsOnlyWith(Code::NodeNotAllowed, source, state.graph));
    }

    {
        TwoStateDocument scene(env, {}, TestCondition::None);
        const Guid condition = scene.go.graph;
        const Guid value =
            scene.AddTo(condition, AnimationTransitionAlphaNodeKey, scene.NoProperties());
        const Guid less = scene.AddTo(condition, "Animation.Less.Float", scene.NoProperties());
        scene.ConnectIn(condition, value, "Value", less, "A");
        scene.ConnectIn(condition, less, "Result", scene.go.result, "Result");
        CHECK(scene.FailsOnlyWith(Code::NodeNotAllowed, value, condition));
    }

    {
        // 쓰지 않는 전이 그래프도 구조와 저장한 자세의 이름은 본다.
        TwoStateDocument scene(env);
        const auto graph = scene.AddEmptyTransitionGraph(scene.go.node);
        const Guid second = scene.AddTo(graph.graph, AnimationOutputNodeKey, scene.NoProperties());
        CHECK(scene.FailsOnlyAt(Code::DuplicateOutput,
                                {{graph.result, graph.graph}, {second, graph.graph}}));
    }

    {
        TwoStateDocument scene(env);
        const auto graph = scene.AddEmptyTransitionGraph(scene.go.node);
        const Guid save = scene.AddTo(graph.graph, AnimationSavePoseNodeKey, env.SavedPoseName(""));
        CHECK(scene.FailsOnlyWith(Code::EmptySavedPoseName, save, graph.graph));
    }

    // 안에 저장한 자세는 바깥에서 읽지 못한다.
    TwoStateDocument scene(env, BlendsWithGraph());
    const auto graph = scene.AddCrossfade(scene.go.node);
    const Guid save =
        scene.AddTo(graph.graph, AnimationSavePoseNodeKey, env.SavedPoseName("Local"));
    scene.ConnectIn(graph.graph,
                    scene.AddTo(graph.graph, AnimationReferencePoseNodeKey, scene.NoProperties()),
                    "Pose", save, "Pose");
    const auto other = scene.AddEmptyState(scene.machine.graph, "Other");
    const Guid use = scene.AddTo(other.graph, AnimationUsePoseNodeKey, env.SavedPoseName("Local"));
    scene.ConnectIn(other.graph, use, "Pose", other.result, "Result");
    CHECK(scene.FailsOnlyWith(Code::SavedPoseOutOfReach, use, other.graph));
}

// 전이 그래프의 결과는 상태들과 같은 종류의 자세다.
TEST(AnimationMachineDiagnostics_TransitionGraphSpaces) {
    ToolsEnv env;
    REQUIRE(env.ready);
    {
        TwoStateDocument scene(env, BlendsWithGraph());
        const auto graph = scene.AddEmptyTransitionGraph(scene.go.node);
        (void)scene.ShowIn(graph, AnimationAdditiveIdentityNodeKey);
        CHECK(scene.FailsOnlyWith(Code::AdditiveMismatch, scene.machine.node));
    }

    // 상태끼리 다르면 전이 그래프가 있어도 한 번만 알린다.
    TwoStateDocument scene(env, BlendsWithGraph());
    (void)scene.AddCrossfade(scene.go.node);
    const auto other = scene.AddEmptyState(scene.machine.graph, "Other");
    (void)scene.ShowIn(other, AnimationAdditiveIdentityNodeKey);
    (void)scene.Go(scene.machine.graph, scene.run.node, other.node);
    CHECK(scene.FailsOnlyWith(Code::AdditiveMismatch, scene.machine.node));
}

TEST(AnimationMachineDiagnostics_TransitionProperties) {
    ToolsEnv env;
    REQUIRE(env.ready);
    const auto fails = [&](Code code, const AnimationStateTransitionProperties& each) noexcept {
        TwoStateDocument scene(env, each);
        return scene.FailsOnlyWith(code, scene.go.node, scene.machine.graph);
    };
    const float nan = platform::PlatformMath::QuietNaN<float>();
    const float infinity = platform::PlatformMath::Infinity<float>();
    for (const float duration : {-1.0f, nan, infinity}) {
        AnimationStateTransitionProperties properties;
        properties.duration = duration;
        CHECK(fails(Code::InvalidProperties, properties));
    }

    for (const float seconds : {nan, infinity}) {
        AnimationStateTransitionProperties trigger;
        trigger.automaticTriggerTime = seconds;
        CHECK(fails(Code::InvalidProperties, trigger));
        AnimationStateTransitionProperties reentry;
        reentry.minTimeBeforeReentry = seconds;
        CHECK(fails(Code::InvalidProperties, reentry));
    }

    // 관성으로 바꾸면 커브를 보지 않는다.
    AnimationStateTransitionProperties properties;
    properties.easing = BlendEasing::Custom;
    CHECK(fails(Code::UnresolvedAsset, properties));
    properties.customCurve = {Guid{3, 1}};
    CHECK(fails(Code::UnresolvedAsset, properties));
    {
        TwoStateDocument scene(env, properties);
        scene.AddAsset(AnimationReferenceKind::Curve, properties.customCurve.value);
        CHECK(scene.Compile());
        CHECK(scene.diagnostics.items.IsEmpty());
    }

    properties.mode = AnimationTransitionMode::Inertial;
    TwoStateDocument scene(env, properties);
    CHECK(scene.Compile());
    CHECK(scene.diagnostics.items.IsEmpty());
}

TEST(AnimationMachineDiagnostics_AdditiveStates) {
    ToolsEnv env;
    REQUIRE(env.ready);
    TwoStateDocument scene(env);
    const Guid clip{1, 1};
    scene.AddAsset(AnimationReferenceKind::Clip, clip, AnimationPoseSpace::LocalAdditive);
    const auto lean = scene.AddEmptyState(scene.machine.graph, "Lean");
    scene.ConnectIn(lean.graph, scene.AddTo(lean.graph, AnimationClipNodeKey, env.ClipAsset(clip)),
                    "Pose", lean.result, "Result");
    // 상태의 자세가 섞이므로 모두 같은 종류여야 한다.
    CHECK(!scene.Compile());
    REQUIRE(!scene.diagnostics.items.IsEmpty());
    for (const nodegraph::GraphDiagnostic& item : scene.diagnostics.items) {
        CHECK(item.code == static_cast<uint32>(Code::AdditiveMismatch) ||
              item.code == static_cast<uint32>(Code::UnreachableState));
    }
}

TEST(AnimationMachineDiagnostics_CycleInACondition) {
    ToolsEnv env;
    REQUIRE(env.ready);
    TwoStateDocument scene(env, {}, TestCondition::None);
    const Guid graph = scene.go.graph;
    const Guid first = scene.AddTo(graph, "Animation.Add.Float", scene.NoProperties());
    const Guid second = scene.AddTo(graph, "Animation.Add.Float", scene.NoProperties());
    const Guid less = scene.AddTo(graph, "Animation.Less.Float", scene.NoProperties());
    scene.ConnectIn(graph, first, "Result", second, "A");
    scene.ConnectIn(graph, second, "Result", first, "A");
    scene.ConnectIn(graph, second, "Result", less, "A");
    scene.ConnectIn(graph, less, "Result", scene.go.result, "Result");
    CHECK(scene.FailsOnlyAt(Code::Cycle, {{first, graph}, {second, graph}}));
}

// 주 그래프의 접힌 노드를 펼치지 못해도 조건 그래프의 문제를 함께 알린다.
TEST(AnimationMachineDiagnostics_CollapsedLoopsInEveryGraph) {
    constexpr Guid SecondInnerGraphId{0x414e494d47524150ull, 78};
    ToolsEnv env;
    REQUIRE(env.ready);
    TwoStateDocument scene(env);
    const Guid parents[] = {MainGraphId, scene.go.graph};
    const Guid inside[] = {InnerGraphId, SecondInnerGraphId};
    Guid owners[2];
    for (usize index = 0; index < 2; ++index) {
        owners[index] =
            scene.AddTo(parents[index], nodegraph::CollapsedNodeTypeName, scene.NoProperties());
        const auto inner = scene.AddCollapsed(owners[index], inside[index], "In", "Out");
        scene.ConnectIn(inside[index], inner.entry, "In", inner.exit, "Out");
        scene.ConnectIn(parents[index], owners[index], "Out", owners[index], "In");
    }

    const auto compiled = scene.Compile();
    CHECK(!compiled && compiled.Error() == ErrorCode::InvalidArgument);
    REQUIRE(scene.diagnostics.items.Size() == 2);
    for (usize index = 0; index < 2; ++index) {
        const nodegraph::GraphDiagnostic& item = scene.diagnostics.items[index];
        CHECK(item.code == static_cast<uint32>(Code::Cycle));
        CHECK(item.node == owners[index] && item.graph == parents[index]);
    }
}

} // namespace animation_machine_diagnostic_tests
