#include "NodeGraphMachineTestSupport.h"

#include <Base/InitializerList.h>
#include <NodeGraph/GraphConnectCheck.h>
#include <NodeGraph/GraphFold.h>

// 하위 그래프를 가진 노드의 시험이다(Docs/Design/NodeGraph 10.2절): GI15–GI17, 연쇄 삭제와
// 되돌리기, AddGraph 순서와 거부, 주인 순환, 놓을 수 있는 그래프, 양 끝이 있어야 하는 노드, 변환
// 노드, AppendOwnedGraphs, 도우미, migration, 접기, 무작위 명령열, 할당 실패, 그래프가 많은 문서.
using namespace rocks;
namespace node_graph_ownership_tests {

using namespace rocks::nodegraph_test;

constexpr Guid NoGuid{};
// 양 끝 노드 사슬의 끝을 받는 노드다.
constexpr Guid SampleSink = Id(282);

bool OwnerHasRule(TestEnv& env, const Sample& sample, GraphInvariant rule) noexcept {
    GraphViolationList violations(env.allocator);
    // 위반이 있으면 검사는 실패를 돌려준다. 무엇이 걸렸는지는 목록으로 본다.
    static_cast<void>(Validate(env, sample.document, &sample.layout, violations));
    for (const GraphViolation& violation : violations.items) {
        if (violation.rule == rule) {
            return true;
        }
    }

    return false;
}

// 문서의 그래프를 고칠 수 있게 찾는다.
Graph* OwnerGraph(Sample& sample, Guid id) noexcept {
    for (Graph& graph : sample.document.graphs) {
        if (graph.id == id) {
            return &graph;
        }
    }

    return nullptr;
}

// 주인이 있는 도메인 그래프를 더한다(배치 포함).
bool AddOwnedGraph(TestEnv& env, Sample& sample, Guid id, uint32 role, Guid owner) noexcept {
    Graph graph(env.allocator);
    graph.id = id;
    graph.role = GraphRole::DomainDefined;
    graph.domainRole = role;
    graph.ownerNode = owner;
    GraphLayout layout(env.allocator);
    layout.graph = id;
    return sample.document.graphs.TryPushBack(Move(graph)) &&
           sample.layout.graphs.TryPushBack(Move(layout));
}

// 버전만 올리는 migration이다.
Result<void> OwnerStepMigrate(const NodeMigrationInput& input, NodeMigrationResult& out) noexcept {
    out.schemaVersion = input.fromVersion + 1;
    return Result<void>::Success();
}

// 기계 표본 위의 mutator 환경이다.
struct OwnerEnv {
    explicit OwnerEnv(TestEnv& testEnv, MutatorEnv::Prepare prepare = &AddMachine) noexcept
        : machine(testEnv), m(testEnv, prepare) {
        ready = machine.ready && m.ready && IsValidDocument(testEnv, m.sample);
    }

    // 목록이 reason으로 거부되고 문서가 그대로인지다.
    bool Rejects(const GraphCommandList& list, GraphCommandReason reason,
                 GraphCommandFailure* out = nullptr) noexcept {
        const Array<uint8> before = m.Bytes();
        GraphCommandFailure failure;
        auto patch = m.Run(list, &failure);
        if (out != nullptr) {
            *out = failure;
        }

        return !patch && failure.reason == reason && SameBytes(m.Bytes(), before);
    }

    const Graph* Find(Guid id) const noexcept {
        return GraphById(m.sample.document, id);
    }

    MachineEnv machine;
    MutatorEnv m;
    bool ready = false;
};

TEST(NodeGraphOwnership_Invariants) {
    TestEnv env;
    MachineEnv machine(env);
    REQUIRE(machine.ready);
    const auto broken = [&env](auto&& change, GraphInvariant rule) noexcept {
        Sample sample(env);
        return AddMachine(env, sample) && change(sample) && OwnerHasRule(env, sample, rule);
    };

    Sample valid(env);
    REQUIRE(AddMachine(env, valid));
    CHECK(IsValidDocument(env, valid));

    // 주 그래프는 주인이 없다.
    CHECK(broken(
        [](Sample& sample) noexcept {
            sample.Main().ownerNode = MachineStateA;
            return true;
        },
        GraphInvariant::BoundaryInterface));

    // 주인이 문서에 없음, 자기 그래프 안의 주인, 종류가 받지 않는 역할, 같은 주인과 역할의 그래프
    // 둘.
    const auto setOwner = [&broken](Guid graph, Guid owner) noexcept {
        return broken(
            [graph, owner](Sample& sample) noexcept {
                Graph* found = OwnerGraph(sample, graph);
                if (found == nullptr) {
                    return false;
                }

                found->ownerNode = owner;
                return true;
            },
            GraphInvariant::DomainOwner);
    };

    CHECK(setOwner(MachineCondition, Id(999)));
    CHECK(setOwner(MachineCondition, MachineConditionOutput));
    CHECK(setOwner(MachineCondition, MachineStateA));
    CHECK(setOwner(MachineGraphB, MachineStateA));
    // 공통 종류는 도메인 그래프의 주인이 아니다.
    CHECK(setOwner(MachineCondition, SampleReroute));
    CHECK(setOwner(MachineCondition, SampleCollapsedNode));

    // 순환: 기계 그래프의 주인이 그 아래 접힌 그래프에 있다.
    CHECK(broken(
        [&env, &machine](Sample& sample) noexcept {
            Graph* fold = OwnerGraph(sample, MachineFold);
            Graph* graph = OwnerGraph(sample, MachineGraph);
            if (fold == nullptr || graph == nullptr ||
                !fold->nodes.TryPushBack(MakeNode(env, Id(230), machine.schema.machine))) {
                return false;
            }

            graph->ownerNode = Id(230);
            return true;
        },
        GraphInvariant::DomainOwner));

    // 주인이 없는 도메인 그래프, 등록되지 않은 주인, migration 전 주인은 받는다.
    {
        Sample sample(env);
        REQUIRE(AddOwnedGraph(env, sample, Id(300), StateRole, NoGuid));
        REQUIRE(AddOwnedGraph(env, sample, Id(301), StateRole, SampleUnknown));
        REQUIRE(AddOwnedGraph(env, sample, Id(302), StateRole, SampleParamA));
        CHECK(OwnerHasRule(env, sample, GraphInvariant::DomainOwner));
        sample.Node(SampleParamA).typeSchemaVersion = TestParamVersion - 1;
        CHECK(IsValidDocument(env, sample));
    }
}

TEST(NodeGraphOwnership_RoleRegistration) {
    TestEnv env;
    REQUIRE(env.ready);
    const OwnedGraphRole repeated[] = {{StateRole, "One", true}, {StateRole, "Two", false}};
    NodeTypeDescriptor descriptor;
    descriptor.type = env.Intern("Test.Repeated");
    descriptor.ownedGraphs = repeated;
    CHECK(!env.registry.RegisterNodeType(env.domain, descriptor, ModuleLease()));

    // 등록은 역할 목록을 복사한다.
    {
        const OwnedGraphRole temporary[] = {{ConditionRole, "Kept", false}};
        descriptor.ownedGraphs = temporary;
        REQUIRE(env.Register(descriptor));
    }

    const RegisteredNodeType* type = env.registry.FindNodeType(env.domain, descriptor.type);
    REQUIRE(type != nullptr);
    CHECK(HasOwnedGraphRole(type->descriptor, ConditionRole));
    CHECK(!HasOwnedGraphRole(type->descriptor, StateRole));
    CHECK(type->descriptor.ownedGraphs[0].title == StringView("Kept"));
}

TEST(NodeGraphOwnership_FindHelpers) {
    TestEnv env;
    OwnerEnv o(env);
    REQUIRE(o.ready);
    const GraphDocument& document = o.m.sample.document;
    const Graph* condition = FindOwnedGraph(document, MachineTransition, ConditionRole);
    REQUIRE(condition != nullptr);
    CHECK(condition->id == MachineCondition);
    CHECK(FindOwnedGraph(document, MachineTransition, BlendRole) == nullptr);
    // 접힌 그래프는 도메인 역할로 찾지 않는다.
    CHECK(FindOwnedGraph(document, MachineFoldNode, 0) == nullptr);
    const Graph* owner = FindOwnerGraph(document, *condition);
    REQUIRE(owner != nullptr);
    CHECK(owner->id == MachineGraph);
    CHECK(FindOwnerGraph(document, *o.Find(SampleMain)) == nullptr);

    const Graph* context = FindContextGraph(document, *o.Find(MachineFold));
    REQUIRE(context != nullptr);
    CHECK(context->id == MachineGraphA);
    CHECK(FindContextGraph(document, *condition) == condition);
}

TEST(NodeGraphOwnership_RemoveOwner) {
    TestEnv env;
    OwnerEnv o(env);
    REQUIRE(o.ready);
    const Array<uint8> before = o.m.Bytes();
    const usize graphs = o.m.sample.document.graphs.Size();

    // 기계를 지우면 그 아래 다섯 그래프가 함께 지워진다. 지울 수 없는 출력도 함께 간다.
    GraphCommandList remove(env.allocator);
    REQUIRE(remove.RemoveNodes(SampleMain, Span<const Guid>(&MachineHost, 1)));
    auto patch = o.m.Run(remove);
    REQUIRE(patch);
    CHECK(o.m.sample.document.graphs.Size() == graphs - 5);
    CHECK(o.Find(MachineFold) == nullptr && o.Find(MachineCondition) == nullptr);
    const Array<uint8> after = o.m.Bytes();
    REQUIRE(o.m.mutator.Undo(TestSource, patch.Value()));
    CHECK(SameBytes(o.m.Bytes(), before));
    REQUIRE(o.m.mutator.Redo(TestSource, patch.Value()));
    CHECK(SameBytes(o.m.Bytes(), after));
    REQUIRE(o.m.mutator.Undo(TestSource, patch.Value()));

    // 출력만 고르면 지울 수 없다.
    GraphCommandList output(env.allocator);
    REQUIRE(output.RemoveNodes(MachineGraphA, Span<const Guid>(&MachineOutputA, 1)));
    CHECK(o.Rejects(output, GraphCommandReason::CannotDelete));
}

TEST(NodeGraphOwnership_RemoveUndeletable) {
    TestEnv env;
    OwnerEnv o(env);
    REQUIRE(o.ready);
    const Name outputType = o.machine.schema.output;

    // 도메인 그래프를 거쳐 닿은 접힌 그래프: 함께 지운다.
    GraphCommandList inFold(env.allocator);
    REQUIRE(inFold.AddNode(MachineFold, MakeNode(env, Id(240), outputType),
                           MakeLayout(env, Id(240), 0, 0)));
    REQUIRE(inFold.RemoveNodes(SampleMain, Span<const Guid>(&MachineHost, 1)));
    auto removed = o.m.Run(inFold);
    REQUIRE(removed);
    REQUIRE(o.m.mutator.Undo(TestSource, removed.Value()));

    // 접힌 그래프 안에 바로 있으면 거부한다.
    GraphCommandList inCollapsed(env.allocator);
    REQUIRE(inCollapsed.AddNode(SampleCollapsed, MakeNode(env, Id(241), outputType),
                                MakeLayout(env, Id(241), 0, 0)));
    REQUIRE(o.m.Run(inCollapsed));
    GraphCommandList removeCollapsed(env.allocator);
    REQUIRE(removeCollapsed.RemoveNodes(SampleMain, Span<const Guid>(&SampleCollapsedNode, 1)));
    CHECK(o.Rejects(removeCollapsed, GraphCommandReason::CannotDelete));

    // 주인이 없는 도메인 그래프는 늘 있는 노드까지 함께 지운다.
    GraphCommandList orphan(env.allocator);
    REQUIRE(orphan.AddGraph(Id(242), GraphRole::DomainDefined, StateRole, "Orphan"));
    REQUIRE(orphan.AddNode(Id(242), MakeNode(env, Id(243), outputType),
                           MakeLayout(env, Id(243), 0, 0)));
    REQUIRE(o.m.Run(orphan));
    GraphCommandList removeOrphan(env.allocator);
    REQUIRE(removeOrphan.RemoveGraph(Id(242)));
    const Array<uint8> before = o.m.Bytes();
    auto gone = o.m.Run(removeOrphan);
    REQUIRE(gone);
    CHECK(o.Find(Id(242)) == nullptr);
    REQUIRE(o.m.mutator.Undo(TestSource, gone.Value()));
    CHECK(SameBytes(o.m.Bytes(), before));
}

// 접힌 그래프 안의 기계는 접힌 노드를 지울 때 함께 지워진다. 지울 수 없는 출력이 도메인 그래프
// 안에만 있기 때문이다.
TEST(NodeGraphOwnership_RemoveCollapsedWithMachine) {
    TestEnv env;
    OwnerEnv o(env);
    REQUIRE(o.ready);
    const Array<uint8> before = o.m.Bytes();
    GraphCommandList list(env.allocator);
    REQUIRE(list.MoveNodesToGraph(SampleMain, Span<const Guid>(&MachineHost, 1), SampleCollapsed));
    REQUIRE(list.RemoveNodes(SampleMain, Span<const Guid>(&SampleCollapsedNode, 1)));
    auto patch = o.m.Run(list);
    REQUIRE(patch);
    CHECK(o.m.sample.document.graphs.Size() == 1);
    REQUIRE(o.m.mutator.Undo(TestSource, patch.Value()));
    CHECK(SameBytes(o.m.Bytes(), before));
}

TEST(NodeGraphOwnership_AddGraphRules) {
    TestEnv env;
    OwnerEnv o(env);
    REQUIRE(o.ready);
    const Array<uint8> before = o.m.Bytes();
    const auto state = [&env, &o](Guid id) noexcept {
        return MakeNode(env, id, o.machine.schema.state);
    };

    // 주인을 앞에서 더해도, 뒤에서 더해도 된다.
    for (const bool ownerFirst : {true, false}) {
        GraphCommandList list(env.allocator);
        if (ownerFirst) {
            REQUIRE(list.AddNode(MachineGraph, state(Id(250)), MakeLayout(env, Id(250), 0, 0)));
        }

        REQUIRE(list.AddGraph(Id(251), GraphRole::DomainDefined, StateRole, "State", Id(250)));
        if (!ownerFirst) {
            REQUIRE(list.AddNode(MachineGraph, state(Id(250)), MakeLayout(env, Id(250), 0, 0)));
        }

        auto patch = o.m.Run(list);
        REQUIRE(patch);
        CHECK(FindOwnedGraph(o.m.sample.document, Id(250), StateRole) != nullptr);
        REQUIRE(o.m.mutator.Undo(TestSource, patch.Value()));
        CHECK(SameBytes(o.m.Bytes(), before));
    }

    // 한 주인이 다른 역할의 그래프를 더 갖는다.
    GraphCommandList blend(env.allocator);
    REQUIRE(
        blend.AddGraph(Id(252), GraphRole::DomainDefined, BlendRole, "Blend", MachineTransition));
    auto blended = o.m.Run(blend);
    REQUIRE(blended);
    REQUIRE(o.m.mutator.Undo(TestSource, blended.Value()));

    GraphCommandList repeated(env.allocator);
    REQUIRE(repeated.AddGraph(Id(252), GraphRole::DomainDefined, ConditionRole, "Condition",
                              MachineTransition));
    CHECK(o.Rejects(repeated, GraphCommandReason::OwnedGraphExists));

    GraphCommandList missing(env.allocator);
    REQUIRE(missing.AddGraph(Id(252), GraphRole::DomainDefined, StateRole, "State", Id(999)));
    CHECK(o.Rejects(missing, GraphCommandReason::OwnerInvalid));

    GraphCommandList wrongRole(env.allocator);
    REQUIRE(
        wrongRole.AddGraph(Id(252), GraphRole::DomainDefined, BlendRole, "Blend", MachineStateA));
    CHECK(o.Rejects(wrongRole, GraphCommandReason::OwnerInvalid));
}

TEST(NodeGraphOwnership_RemoveGraph) {
    TestEnv env;
    OwnerEnv o(env);
    REQUIRE(o.ready);
    const Array<uint8> before = o.m.Bytes();
    // 도메인 그래프는 주인을 두고 지울 수 있다.
    GraphCommandList condition(env.allocator);
    REQUIRE(condition.RemoveGraph(MachineCondition));
    auto patch = o.m.Run(condition);
    REQUIRE(patch);
    CHECK(NodeById(*o.Find(MachineGraph), MachineTransition) != nullptr);
    CHECK(o.Find(MachineCondition) == nullptr);
    REQUIRE(o.m.mutator.Undo(TestSource, patch.Value()));
    CHECK(SameBytes(o.m.Bytes(), before));

    GraphCommandList fold(env.allocator);
    REQUIRE(fold.RemoveGraph(MachineFold));
    CHECK(o.Rejects(fold, GraphCommandReason::GraphReferenced));
}

TEST(NodeGraphOwnership_OwnerCycle) {
    TestEnv env;
    OwnerEnv o(env);
    REQUIRE(o.ready);
    for (const Guid target : {MachineGraphA, MachineFold, MachineCondition}) {
        GraphCommandList list(env.allocator);
        REQUIRE(list.MoveNodesToGraph(SampleMain, Span<const Guid>(&MachineHost, 1), target));
        CHECK(o.Rejects(list, GraphCommandReason::OwnerCycle));
    }

    // 노드보다 그래프를 먼저 더한 목록에서 노드를 자기 그래프 안에 둔다.
    for (const bool insert : {false, true}) {
        GraphCommandList list(env.allocator);
        REQUIRE(list.AddGraph(Id(260), GraphRole::DomainDefined, MachineRole, "Machine", Id(261)));
        const GraphNode node = MakeNode(env, Id(261), o.machine.schema.machine);
        const NodeLayout layout = MakeLayout(env, Id(261), 0, 0);
        REQUIRE(insert ? list.InsertNode(Id(260), node, layout)
                       : list.AddNode(Id(260), node, layout));
        CHECK(o.Rejects(list, GraphCommandReason::OwnerCycle));
    }
}

TEST(NodeGraphOwnership_CanPlaceNode) {
    TestEnv env;
    OwnerEnv o(env);
    REQUIRE(o.ready);
    const auto denied = [&](Guid graph, Name type, bool insert) noexcept {
        GraphCommandList list(env.allocator);
        const GraphNode node = MakeNode(env, Id(270), type);
        const NodeLayout layout = MakeLayout(env, Id(270), 0, 0);
        const auto added =
            insert ? list.InsertNode(graph, node, layout) : list.AddNode(graph, node, layout);
        return added && o.Rejects(list, GraphCommandReason::NodeNotAllowed);
    };

    for (const bool insert : {false, true}) {
        CHECK(denied(SampleMain, o.machine.schema.state, insert));
        CHECK(denied(MachineGraph, env.typeAdd, insert));
        CHECK(denied(MachineGraph, env.reroute, insert));
        // 접힌 그래프 안은 바깥 도메인 그래프의 규칙을 따른다.
        CHECK(denied(MachineFold, o.machine.schema.state, insert));
    }

    // 등록되지 않은 종류는 묻지 않는다.
    GraphCommandList unknown(env.allocator);
    REQUIRE(unknown.InsertNode(MachineGraph, MakeNode(env, Id(271), env.typeUnknown),
                               MakeLayout(env, Id(271), 0, 0)));
    CHECK(o.m.Run(unknown));

    // 옮긴 노드는 놓은 명령의 번호로 거부한다.
    GraphCommandList move(env.allocator);
    REQUIRE(move.RenameGraph(MachineGraph, "Renamed"));
    REQUIRE(move.MoveNodesToGraph(SampleMain, Span<const Guid>(&SampleDefaults, 1), MachineGraph));
    REQUIRE(move.Disconnect(SampleMain, MakeEdge(SampleParamA, env.pinValue, SampleAdd, env.pinA)));
    GraphCommandList cut(env.allocator);
    REQUIRE(cut.Disconnect(SampleMain,
                           MakeEdge(SampleUnknown, env.pinOther, SampleDefaults, env.pinB)));
    REQUIRE(o.m.Run(cut));
    GraphCommandFailure failure;
    CHECK(o.Rejects(move, GraphCommandReason::NodeNotAllowed, &failure));
    CHECK(failure.command == 1 && failure.graph == MachineGraph && failure.node == SampleDefaults);

    // 뒤에서 지운 노드는 판정하지 않는다.
    GraphCommandList temporary(env.allocator);
    const Guid gone = Id(272);
    REQUIRE(temporary.AddNode(MachineGraph, MakeNode(env, gone, env.typeAdd),
                              MakeLayout(env, gone, 0, 0)));
    REQUIRE(temporary.RemoveNodes(MachineGraph, Span<const Guid>(&gone, 1)));
    REQUIRE(temporary.RenameGraph(MachineGraph, "Renamed"));
    CHECK(o.m.Run(temporary));
}

// 접힌 노드를 옮기면 그 안의 노드도 새 자리에서 판정한다. 도메인 그래프에서는 멈춘다.
TEST(NodeGraphOwnership_CanPlaceFoldedNodes) {
    TestEnv env;
    OwnerEnv o(env);
    REQUIRE(o.ready);
    GraphCommandList cut(env.allocator);
    REQUIRE(cut.Disconnect(
        MachineGraphA, MakeEdge(MachineFoldNode, env.pinResult, MachineOutputA, env.pinResult)));
    REQUIRE(o.m.Run(cut));
    GraphCommandList move(env.allocator);
    REQUIRE(
        move.MoveNodesToGraph(MachineGraphA, Span<const Guid>(&MachineFoldNode, 1), SampleMain));
    o.machine.schema.deniedInMain = env.typeAdd;
    GraphCommandFailure failure;
    CHECK(o.Rejects(move, GraphCommandReason::NodeNotAllowed, &failure));
    CHECK(failure.graph == MachineFold && failure.node == MachineFoldAdd);

    // 기계 노드를 옮길 때 상태 그래프 안의 Add는 주 그래프의 규칙과 무관하다.
    GraphCommandList out(env.allocator);
    REQUIRE(out.MoveNodesToGraph(SampleMain, Span<const Guid>(&MachineHost, 1), SampleCollapsed));
    REQUIRE(o.m.Run(out));
    o.machine.schema.deniedInMain = Name();
    CHECK(o.m.Run(move));
    o.machine.schema.deniedInMain = env.typeAdd;
    CHECK(IsValidDocument(env, o.m.sample));
}

// 입력 여럿을 받는 양 끝 노드를 더한다: ParamA·ParamB → Id(280) → Id(281) → SampleSink.Items.
bool AddLinks(TestEnv& env, Sample& sample) noexcept {
    PinDescriptor in = InputPin(env.pinIn, TestFloatType, "In");
    in.maxEdges = UnlimitedEdges;
    const PinDescriptor pins[] = {in, OutputPin(env.pinOut, TestFloatType, "Out")};
    NodeTypeDescriptor link;
    link.type = env.Intern("Test.Link");
    link.staticPins = pins;
    link.capabilities = DefaultNodeCapabilities | NodeCapabilities::RequiresBothEnds;
    Array<GraphNode>& nodes = sample.Main().nodes;
    Array<GraphEdge>& edges = sample.Main().edges;
    Array<NodeLayout>& layouts = sample.layout.graphs[0].nodes;
    if (!env.Register(link) || !nodes.TryPushBack(MakeNode(env, Id(280), link.type)) ||
        !nodes.TryPushBack(MakeNode(env, Id(281), link.type)) ||
        !layouts.TryPushBack(MakeLayout(env, Id(280), 0, 0)) ||
        !layouts.TryPushBack(MakeLayout(env, Id(281), 0, 0))) {
        return false;
    }

    return edges.TryPushBack(MakeEdge(SampleParamA, env.pinValue, Id(280), env.pinIn)) &&
           edges.TryPushBack(MakeEdge(SampleParamB, env.pinValue, Id(280), env.pinIn)) &&
           edges.TryPushBack(MakeEdge(Id(280), env.pinOut, Id(281), env.pinIn)) &&
           edges.TryPushBack(MakeEdge(Id(281), env.pinOut, SampleSink, env.pinItems)) &&
           nodes.TryPushBack(MakeNode(env, SampleSink, env.typeMulti)) &&
           layouts.TryPushBack(MakeLayout(env, SampleSink, 0, 0));
}

TEST(NodeGraphOwnership_RequiresBothEnds) {
    TestEnv env;
    OwnerEnv o(env);
    REQUIRE(o.ready);
    const Array<uint8> before = o.m.Bytes();

    // 상태를 지우면 전이와 조건 그래프도 지워진다. 전이를 함께 골라도 결과가 같다.
    const Guid both[] = {MachineStateB, MachineTransition};
    Array<uint8> expected(env.allocator);
    for (const usize count : {usize{1}, usize{2}}) {
        GraphCommandList list(env.allocator);
        REQUIRE(list.RemoveNodes(MachineGraph, Span<const Guid>(both, count)));
        auto patch = o.m.Run(list);
        REQUIRE(patch);
        CHECK(NodeById(*o.Find(MachineGraph), MachineTransition) == nullptr);
        CHECK(o.Find(MachineCondition) == nullptr && o.Find(MachineGraphB) == nullptr);
        CHECK(o.Find(MachineGraphA) != nullptr);
        if (count == 1) {
            expected = o.m.Bytes();
        } else {
            CHECK(SameBytes(o.m.Bytes(), expected));
        }

        REQUIRE(o.m.mutator.Undo(TestSource, patch.Value()));
        CHECK(SameBytes(o.m.Bytes(), before));
    }

    // 끊기는 노드를 지우지 않는다.
    GraphCommandList cut(env.allocator);
    REQUIRE(cut.Disconnect(MachineGraph,
                           MakeEdge(MachineStateA, env.pinOut, MachineTransition, env.pinIn)));
    REQUIRE(o.m.Run(cut));
    CHECK(NodeById(*o.Find(MachineGraph), MachineTransition) != nullptr);
}

TEST(NodeGraphOwnership_RequiresBothEndsChain) {
    TestEnv env;
    REQUIRE(env.ready);
    MutatorEnv m(env, &AddLinks);
    REQUIRE(m.ready);
    // 간선이 하나 남으면 그대로 둔다.
    GraphCommandList one(env.allocator);
    REQUIRE(one.RemoveNodes(SampleMain, Span<const Guid>(&SampleParamA, 1)));
    auto first = m.Run(one);
    REQUIRE(first);
    CHECK(NodeById(m.sample.Main(), Id(280)) != nullptr);

    // 마지막 간선까지 없어지면 이어진 둘이 차례로 지워진다.
    GraphCommandList two(env.allocator);
    REQUIRE(two.RemoveNodes(SampleMain, Span<const Guid>(&SampleParamB, 1)));
    auto second = m.Run(two);
    REQUIRE(second);
    CHECK(NodeById(m.sample.Main(), Id(280)) == nullptr);
    CHECK(NodeById(m.sample.Main(), Id(281)) == nullptr);
    CHECK(NodeById(m.sample.Main(), SampleSink) != nullptr);
}

// 처음부터 비어 있던 쪽은 까닭이 되지 않는다. 간선이 있던 쪽이 모두 없어질 때만 지운다.
TEST(NodeGraphOwnership_RequiresBothEndsHalfOpen) {
    TestEnv env;
    REQUIRE(env.ready);
    MutatorEnv m(env, &AddLinks);
    REQUIRE(m.ready);
    GraphCommandList open(env.allocator);
    REQUIRE(open.Disconnect(SampleMain, MakeEdge(Id(280), env.pinOut, Id(281), env.pinIn)));
    REQUIRE(m.Run(open));
    GraphCommandList one(env.allocator);
    REQUIRE(one.RemoveNodes(SampleMain, Span<const Guid>(&SampleParamA, 1)));
    REQUIRE(m.Run(one));
    CHECK(NodeById(m.sample.Main(), Id(280)) != nullptr);
    CHECK(NodeById(m.sample.Main(), Id(281)) != nullptr);
    GraphCommandList two(env.allocator);
    REQUIRE(two.RemoveNodes(SampleMain, Span<const Guid>(&SampleParamB, 1)));
    REQUIRE(m.Run(two));
    CHECK(NodeById(m.sample.Main(), Id(280)) == nullptr);
    CHECK(NodeById(m.sample.Main(), Id(281)) != nullptr);
}

// migration 전 노드와 등록되지 않은 종류의 노드도 주인이다. 자기 그래프 안으로 옮길 수 없고, 지우면
// 그래프도 함께 지워진다.
TEST(NodeGraphOwnership_OldAndUnknownOwners) {
    TestEnv env;
    REQUIRE(env.ready);
    NodeTypeDescriptor owner;
    owner.type = env.Intern("Test.Owner");
    owner.schemaVersion = 2;
    owner.migrate = &OwnerStepMigrate;
    REQUIRE(env.Register(owner));
    const Name owners[] = {owner.type, env.typeUnknown};
    for (const Name type : owners) {
        Sample sample(env);
        // 주인 → 도메인 그래프 Id(296) → 접힌 노드 Id(297) → 접힌 그래프 Id(298).
        REQUIRE(sample.Main().nodes.TryPushBack(MakeNode(env, Id(295), type, 1)));
        REQUIRE(sample.layout.graphs[0].nodes.TryPushBack(MakeLayout(env, Id(295), 0, 0)));
        REQUIRE(AddOwnedGraph(env, sample, Id(296), StateRole, Id(295)));
        const auto place = [&env, &sample](GraphNode node) noexcept {
            const usize last = sample.document.graphs.Size() - 1;
            return sample.layout.graphs[last].nodes.TryPushBack(MakeLayout(env, node.id, 0, 0)) &&
                   sample.document.graphs[last].nodes.TryPushBack(Move(node));
        };

        REQUIRE(place(MakeNode(env, Id(297), env.registry.CollapsedType())));
        REQUIRE(AddOwnedGraph(env, sample, Id(298), 0, Id(297)));
        sample.document.graphs[sample.document.graphs.Size() - 1].role = GraphRole::Collapsed;
        REQUIRE(place(MakeNode(env, Id(299), env.registry.GraphInputType())));
        REQUIRE(place(MakeNode(env, Id(300), env.registry.GraphOutputType())));
        REQUIRE(
            CanonicalizeGraphDocument(sample.document, &sample.layout, env.names, env.allocator));
        REQUIRE(IsValidDocument(env, sample));
        const Array<uint8> before = DocumentBytes(env, sample.document, sample.layout);
        SeededGraphIdSource ids(TestIdSeed, Id(0xA55E8));
        GraphMutator mutator(sample.document, sample.layout, env.registry, ids);
        REQUIRE(mutator.Initialize());

        const Guid node = Id(295);
        for (const Guid target : {Id(296), Id(298)}) {
            GraphCommandList move(env.allocator);
            REQUIRE(move.MoveNodesToGraph(SampleMain, Span<const Guid>(&node, 1), target));
            GraphCommandFailure failure;
            CHECK(!mutator.Execute(TestSource, mutator.Revision(), move, &failure));
            CHECK(failure.reason == GraphCommandReason::OwnerCycle);
            CHECK(SameBytes(DocumentBytes(env, sample.document, sample.layout), before));
        }

        GraphCommandList remove(env.allocator);
        REQUIRE(remove.RemoveNodes(SampleMain, Span<const Guid>(&node, 1)));
        auto patch = mutator.Execute(TestSource, mutator.Revision(), remove);
        REQUIRE(patch);
        CHECK(GraphById(sample.document, Id(296)) == nullptr);
        CHECK(GraphById(sample.document, Id(298)) == nullptr);
        REQUIRE(mutator.Undo(TestSource, patch.Value()));
        CHECK(SameBytes(DocumentBytes(env, sample.document, sample.layout), before));
    }
}

TEST(NodeGraphOwnership_ConversionNode) {
    TestEnv env;
    OwnerEnv o(env);
    REQUIRE(o.ready);
    const Array<uint8> before = o.m.Bytes();

    // 미리 보기도 변환으로 답한다.
    const ConnectEnd from{PinRef{MachineStateB, env.pinOut}, PinDirection::Output};
    const ConnectEnd to{PinRef{MachineStateA, env.pinIn}, PinDirection::Input};
    auto check = CheckConnection(o.m.mutator.View(), MachineGraph, from, to, env.allocator);
    REQUIRE(check);
    CHECK(check.Value().block == ConnectBlock::None);
    CHECK(check.Value().verdict.action == ConnectAction::MakeWithConversion);

    GraphCommandList list(env.allocator);
    REQUIRE(
        list.Connect(MachineGraph, MakeEdge(MachineStateB, env.pinOut, MachineStateA, env.pinIn)));
    auto patch = o.m.Run(list);
    REQUIRE(patch);
    const Graph& machine = *o.Find(MachineGraph);
    Guid created;
    for (const GraphNode& node : machine.nodes) {
        if (node.type == o.machine.schema.transition && !(node.id == MachineTransition)) {
            created = node.id;
            Array<uint8> properties(env.allocator);
            REQUIRE(FillRecord(properties, TestTransitionStruct, 1, NewTransitionValue));
            CHECK(SameBytes(node.properties.bytes, properties));
        }
    }

    // 속성과 조건 그래프가 메뉴로 만들 때와 같다. 섞기 그래프는 만들지 않는다.
    REQUIRE(!(created == NoGuid));
    const Graph* condition = FindOwnedGraph(o.m.sample.document, created, ConditionRole);
    REQUIRE(condition != nullptr);
    REQUIRE(condition->nodes.Size() == 1);
    CHECK(condition->nodes[0].type == o.machine.schema.output);
    CHECK(FindOwnedGraph(o.m.sample.document, created, BlendRole) == nullptr);
    REQUIRE(o.m.mutator.Undo(TestSource, patch.Value()));
    CHECK(SameBytes(o.m.Bytes(), before));
}

TEST(NodeGraphOwnership_AppendOwnedGraphs) {
    TestEnv env;
    OwnerEnv o(env);
    REQUIRE(o.ready);
    const auto append = [&](Name type, GraphCommandList& out) noexcept {
        return AppendOwnedGraphs(o.m.mutator.View(), type, Id(290), o.m.ids, out);
    };

    GraphCommandList transition(env.allocator);
    REQUIRE(append(o.machine.schema.transition, transition));
    REQUIRE(transition.Size() == 2);
    CHECK(transition.View()[0].kind == GraphCommandKind::AddGraph);
    CHECK(transition.View()[0].domainRole == ConditionRole);
    CHECK(transition.View()[0].title.View() == StringView("Condition"));
    CHECK(transition.View()[1].kind == GraphCommandKind::AddNode);
    CHECK(transition.View()[1].graph == transition.View()[0].graph);

    // 역할이 여럿이면 적힌 순서대로 모두 만든다.
    const OwnedGraphRole roles[] = {{StateRole, "First", true}, {ConditionRole, "Second", true}};
    NodeTypeDescriptor two;
    two.type = env.Intern("Test.Two");
    two.ownedGraphs = roles;
    REQUIRE(env.Register(two));
    GraphCommandList both(env.allocator);
    REQUIRE(append(two.type, both));
    REQUIRE(both.Size() == 4);
    CHECK(both.View()[0].domainRole == StateRole && both.View()[2].domainRole == ConditionRole);

    GraphCommandList none(env.allocator);
    REQUIRE(append(env.typeAdd, none));
    REQUIRE(append(env.typeUnknown, none));
    CHECK(none.Size() == 0);

    GraphCommandList nested(env.allocator);
    auto refused = append(o.machine.schema.nested, nested);
    REQUIRE(!refused);
    CHECK(refused.Error() == ErrorCode::Unsupported);
}

Result<void> OwnerToAddMigrate(const NodeMigrationInput& input, NodeMigrationResult& out) noexcept {
    auto type = input.names.TryIntern("Test.Add");
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    out.type = type.Value();
    out.schemaVersion = 1;
    return Result<void>::Success();
}

// 새 버전이 역할을 없앴거나 역할이 없는 종류로 바뀌면 그 노드의 migration을 거부한다. 역할을 지키면
// 된다. 거부한 노드와 그래프는 그대로 남는다.
TEST(NodeGraphOwnership_Migration) {
    struct Case {
        MigrateFn migrate;
        bool keepsRole;
        bool accepted;
    };

    const Case cases[] = {{&OwnerStepMigrate, true, true},
                          {&OwnerStepMigrate, false, false},
                          {&OwnerToAddMigrate, true, false}};
    for (const Case& item : cases) {
        TestEnv env;
        REQUIRE(env.ready);
        NodeTypeDescriptor owner;
        owner.type = env.Intern("Test.Owner");
        owner.schemaVersion = 2;
        owner.migrate = item.migrate;
        if (item.keepsRole) {
            owner.ownedGraphs = StateOwnedGraphs;
        }

        REQUIRE(env.Register(owner));
        Sample sample(env);
        REQUIRE(sample.Main().nodes.TryPushBack(MakeNode(env, Id(295), owner.type, 1)));
        REQUIRE(sample.layout.graphs[0].nodes.TryPushBack(MakeLayout(env, Id(295), 0, 0)));
        REQUIRE(AddOwnedGraph(env, sample, Id(296), StateRole, Id(295)));
        REQUIRE(
            CanonicalizeGraphDocument(sample.document, &sample.layout, env.names, env.allocator));
        const Array<uint8> before = DocumentBytes(env, sample.document, sample.layout);
        SeededGraphIdSource ids(TestIdSeed, Id(0xA55E7));
        GraphMutator mutator(sample.document, sample.layout, env.registry, ids);
        REQUIRE(mutator.Initialize());
        GraphMigrationReport report(env.allocator);
        REQUIRE(mutator.Migrate(TestSource, report));
        const GraphMigrationEntry* found = nullptr;
        for (const GraphMigrationEntry& entry : report.entries) {
            if (entry.node == Id(295)) {
                found = &entry;
            }
        }

        REQUIRE(found != nullptr);
        CHECK(found->failure ==
              (item.accepted ? GraphCommandReason::None : GraphCommandReason::MigrationInvalid));
        CHECK(FindOwnedGraph(sample.document, Id(295), StateRole) != nullptr);
        const GraphNode* node = NodeById(sample.Main(), Id(295));
        REQUIRE(node != nullptr);
        CHECK(node->type == owner.type);
        CHECK(node->typeSchemaVersion == (item.accepted ? 2u : 1u));
        CHECK(SameBytes(DocumentBytes(env, sample.document, sample.layout), before) !=
              item.accepted);
    }
}

// 주인 노드를 접었다 펼쳐도 그 그래프는 그대로다. 접힌 노드를 받지 않는 그래프에서는 접지 못한다.
TEST(NodeGraphOwnership_FoldOwner) {
    TestEnv env;
    OwnerEnv o(env);
    REQUIRE(o.ready);
    auto before = ComputeSemanticHash(o.m.sample.document, env.registry, env.allocator);
    REQUIRE(before);
    GraphCommandList collapse(env.allocator);
    REQUIRE(BuildCollapseCommands(o.m.mutator.View(), &o.m.sample.layout, SampleMain,
                                  Span<const Guid>(&MachineHost, 1), o.m.ids, collapse));
    REQUIRE(o.m.Run(collapse));
    const Graph* folded = FindOwnerGraph(o.m.sample.document, *o.Find(MachineGraph));
    REQUIRE(folded != nullptr);
    CHECK(folded->role == GraphRole::Collapsed);
    const Guid node = folded->ownerNode;
    GraphCommandList expand(env.allocator);
    REQUIRE(BuildExpandCommands(o.m.mutator.View(), SampleMain, node, expand));
    REQUIRE(o.m.Run(expand));
    auto after = ComputeSemanticHash(o.m.sample.document, env.registry, env.allocator);
    REQUIRE(after);
    CHECK(after.Value() == before.Value());

    GraphCommandList inMachine(env.allocator);
    auto refused = BuildCollapseCommands(o.m.mutator.View(), &o.m.sample.layout, MachineGraph,
                                         Span<const Guid>(&MachineStateA, 1), o.m.ids, inMachine);
    REQUIRE(!refused);
    CHECK(refused.Error() == ErrorCode::Unsupported);

    // 상태 그래프 안에서는 접힌다.
    GraphCommandList inState(env.allocator);
    REQUIRE(BuildCollapseCommands(o.m.mutator.View(), &o.m.sample.layout, MachineGraphA,
                                  Span<const Guid>(&MachineFoldNode, 1), o.m.ids, inState));
    CHECK(o.m.Run(inState));
}

// 정해진 seed의 무작위 명령열이다. mutator가 명령마다 전체 불변식을 확인한다. 끝까지 되돌리면
// 처음과 같은 byte다.
TEST(NodeGraphOwnership_RandomSequence) {
    constexpr uint32 Steps = 160;
    TestEnv env;
    OwnerEnv o(env);
    REQUIRE(o.ready);
    const Array<uint8> before = o.m.Bytes();
    Array<GraphPatch> patches(env.allocator);
    uint64 state = 0x4f574e4552ull;
    const auto next = [&state](usize bound) noexcept {
        // 64비트 선형 합동 발생기다(Knuth MMIX 상수). 위쪽 비트를 쓴다.
        state = state * 6364136223846793005ull + 1442695040888963407ull;
        return static_cast<usize>((state >> 33) % bound);
    };

    uint32 accepted = 0;
    for (uint32 step = 0; step < Steps; ++step) {
        const Array<Graph>& graphs = o.m.sample.document.graphs;
        const Graph& graph = graphs[next(graphs.Size())];
        const Guid graphId = graph.id;
        GraphCommandList list(env.allocator);
        const usize action = next(6);
        if (action < 2) {
            const Name types[] = {o.machine.schema.state, o.machine.schema.machine, env.typeAdd};
            auto id = o.m.ids.Next();
            REQUIRE(id);
            const Name type = types[next(3)];
            REQUIRE(list.AddNode(graphId, MakeNode(env, id.Value(), type),
                                 MakeLayout(env, id.Value(), 0, 0)));
            REQUIRE(AppendOwnedGraphs(o.m.mutator.View(), type, id.Value(), o.m.ids, list));
        } else if (graph.nodes.IsEmpty()) {
            continue;
        } else {
            const Guid node = graph.nodes[next(graph.nodes.Size())].id;
            const Guid other = graph.nodes[next(graph.nodes.Size())].id;
            if (action == 2) {
                REQUIRE(list.RemoveNodes(graphId, Span<const Guid>(&node, 1)));
            } else if (action == 3) {
                REQUIRE(list.MoveNodesToGraph(graphId, Span<const Guid>(&node, 1),
                                              graphs[next(graphs.Size())].id));
            } else if (action == 4) {
                REQUIRE(list.Connect(graphId, MakeEdge(node, env.pinOut, other, env.pinIn)));
            } else {
                REQUIRE(list.RemoveGraph(graphId));
            }
        }

        const Array<uint8> current = o.m.Bytes();
        auto patch = o.m.Run(list);
        if (!patch) {
            CHECK(SameBytes(o.m.Bytes(), current));
            continue;
        }

        ++accepted;
        REQUIRE(patches.TryPushBack(Move(patch.Value())));
    }

    CHECK(accepted > Steps / 4);
    CHECK(IsValidDocument(env, o.m.sample));
    while (!patches.IsEmpty()) {
        REQUIRE(o.m.mutator.Undo(TestSource, patches[patches.Size() - 1]));
        REQUIRE(patches.TryRemoveAt(patches.Size() - 1));
    }

    CHECK(SameBytes(o.m.Bytes(), before));
}

// 할당이 어디서 실패해도 문서가 그대로다. 성공할 때까지 실패 자리를 하나씩 늦춘다.
TEST(NodeGraphOwnership_AllocationFailure) {
    TestEnv env;
    MachineEnv machine(env);
    REQUIRE(machine.ready);
    Sample sample(env);
    REQUIRE(AddMachine(env, sample));
    REQUIRE(CanonicalizeGraphDocument(sample.document, &sample.layout, env.names, env.allocator));
    FailFromAllocator failing(env.allocator);
    GraphDocument document(failing);
    GraphDocumentLayout layout(failing);
    REQUIRE(CloneGraphDocument(sample.document, document));
    REQUIRE(CloneGraphDocumentLayout(sample.layout, layout));
    const auto run = [&](const GraphCommandList& list) noexcept {
        const Array<uint8> before = DocumentBytes(env, document, layout);
        uint64 failures = 0;
        for (uint64 attempt = 1; attempt <= FailureAttemptLimit; ++attempt) {
            SeededGraphIdSource ids(TestIdSeed, Id(0xFA12));
            GraphMutator mutator(document, layout, env.registry, ids);
            if (!mutator.Initialize()) {
                return false;
            }

            failing.FailFrom(attempt);
            auto patch = mutator.Execute(TestSource, mutator.Revision(), list);
            failing.FailFrom(0);
            if (patch) {
                return failures > 0 && mutator.Undo(TestSource, patch.Value()) &&
                       SameBytes(DocumentBytes(env, document, layout), before);
            }

            ++failures;
            if (patch.Error() != ErrorCode::OutOfMemory ||
                !SameBytes(DocumentBytes(env, document, layout), before)) {
                return false;
            }
        }

        return false;
    };

    GraphCommandList remove(env.allocator);
    REQUIRE(remove.RemoveNodes(MachineGraph, Span<const Guid>(&MachineStateA, 1)));
    REQUIRE(remove.RemoveNodes(SampleMain, Span<const Guid>(&MachineHost, 1)));
    CHECK(run(remove));
    GraphCommandList connect(env.allocator);
    REQUIRE(connect.Connect(MachineGraph,
                            MakeEdge(MachineStateB, env.pinOut, MachineStateA, env.pinIn)));
    CHECK(run(connect));
}

// 그래프가 많은 문서에서도 놓은 노드만 판정한다.
TEST(NodeGraphOwnership_ManyGraphs) {
    constexpr uint32 States = 2000;
    constexpr uint64 FirstState = 100000;
    constexpr uint64 FirstGraph = 200000;
    TestEnv env;
    OwnerEnv o(env);
    REQUIRE(o.ready);
    GraphCommandList many(env.allocator);
    for (uint32 index = 0; index < States; ++index) {
        const Guid node = Id(FirstState + index);
        REQUIRE(many.AddNode(MachineGraph, MakeNode(env, node, o.machine.schema.state),
                             MakeLayout(env, node, 0, 0)));
        REQUIRE(many.AddGraph(Id(FirstGraph + index), GraphRole::DomainDefined, StateRole, "State",
                              node));
    }

    REQUIRE(o.m.Run(many));
    CHECK(o.m.sample.document.graphs.Size() > States);
    o.machine.schema.placeQueries = 0;
    GraphCommandList one(env.allocator);
    const Guid added = Id(FirstState + States);
    REQUIRE(one.AddNode(MachineGraph, MakeNode(env, added, o.machine.schema.state),
                        MakeLayout(env, added, 0, 0)));
    REQUIRE(
        one.AddGraph(Id(FirstGraph + States), GraphRole::DomainDefined, StateRole, "State", added));
    auto patch = o.m.Run(one);
    REQUIRE(patch);
    CHECK(o.machine.schema.placeQueries == 1);
    REQUIRE(o.m.mutator.Undo(TestSource, patch.Value()));
    CHECK(o.Find(Id(FirstGraph + States)) == nullptr);
}

} // namespace node_graph_ownership_tests
