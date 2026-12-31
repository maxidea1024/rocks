#include "GraphToolsTestSupport.h"

#include <Base/InitializerList.h>
#include <NodeGraph/GraphOwnership.h>
#include <NodeGraph/Tests/NodeGraphMachineTestSupport.h>
#include <NodeGraphTools/GraphLinkEnds.h>
#include <NodeGraphTools/GraphRelink.h>

// 화살표의 끝을 옮기는 명령의 시험이다(Docs/Design/NodeGraph 11.4.23절 GD-V173): 연결 노드가 있는
// 화살표와 없는 화살표, 판정이 옛 간선을 바꾸는 도메인과 아닌 도메인, 밖의 간선이 끊기는 경우,
// 할당 실패. 상태 기계의 규칙은 AnimationGraphTools의 시험에 있다.
using namespace rocks;
namespace graph_relink_tests {

using namespace rocks::nodegraph_tools_test;

constexpr Guid RelinkStateC = Id(400);

struct RelinkEnv {
    RelinkEnv() noexcept : machine(tools.env), m(tools.env, &AddMachine) {
        ready = tools.ready && machine.ready && m.ready && AddState();
    }

    bool AddState() noexcept {
        TestEnv& env = tools.env;
        GraphCommandList list(env.allocator);
        const GraphNode node = MakeNode(env, RelinkStateC, machine.schema.state);
        return list.AddNode(MachineGraph, node, MakeLayout(env, RelinkStateC, 0.0f, 0.0f)) &&
               AppendOwnedGraphs(m.mutator.View(), node.type, node.id, m.ids, list) && m.Run(list);
    }

    GraphRelink Move(Span<const Guid> links, Guid node, bool movesTarget) noexcept {
        GraphRelink relink;
        relink.graph = MachineGraph;
        relink.links = links;
        relink.movesTarget = movesTarget;
        relink.newEnd = PinRef{node, movesTarget ? tools.env.pinIn : tools.env.pinOut};
        return relink;
    }

    // 연결 노드가 없는 간선을 옮긴다.
    GraphRelink MoveEdge(const GraphEdge& edge, PinRef end, bool movesTarget) noexcept {
        GraphRelink relink;
        relink.graph = SampleMain;
        relink.edge = edge;
        relink.movesTarget = movesTarget;
        relink.newEnd = end;
        return relink;
    }

    GraphRelinkIssue Issue(const GraphRelink& relink) noexcept {
        auto check = CheckGraphRelink(m.mutator.View(), relink, tools.env.allocator);
        CHECK(check);
        // 명령도 같은 판정을 쓴다.
        GraphCommandList list(tools.env.allocator);
        auto built = AppendGraphRelink(m.mutator.View(), relink, tools.env.allocator, list);
        CHECK(built.IsOk() == check.Value().Allowed());
        CHECK(built || (built.Error() == ErrorCode::InvalidArgument && list.Size() == 0));
        return check.Value().issue;
    }

    bool HasEdge(Guid graph, const GraphEdge& edge) noexcept {
        for (const GraphEdge& each : GraphById(m.sample.document, graph)->edges) {
            if (each.fromNode == edge.fromNode && each.fromPin == edge.fromPin &&
                each.toNode == edge.toNode && each.toPin == edge.toPin) {
                return true;
            }
        }

        return false;
    }

    ToolsEnv tools;
    MachineEnv machine;
    MutatorEnv m;
    bool ready = false;
};

TEST(GraphRelink_LinkEnds) {
    RelinkEnv s;
    REQUIRE(s.ready);
    TestEnv& env = s.tools.env;
    GraphLinkEnds ends;
    const auto isLink = [&](Guid node) noexcept {
        auto found = FindGraphLinkEnds(s.m.mutator.View(), MachineGraph, node, env.allocator, ends);
        CHECK(found);
        return found.Value();
    };
    REQUIRE(isLink(MachineTransition));
    CHECK(ends.source.fromNode == MachineStateA && ends.source.toNode == MachineTransition);
    CHECK(ends.target.fromNode == MachineTransition && ends.target.toNode == MachineStateB);
    CHECK(!isLink(MachineStateA) && !isLink(Id(999)));

    // 도착이 둘이면 화살표가 아니다.
    GraphCommandList second(env.allocator);
    REQUIRE(second.Connect(MachineGraph,
                           MakeEdge(MachineTransition, env.pinOut, RelinkStateC, env.pinIn)));
    REQUIRE(s.m.Run(second));
    CHECK(!isLink(MachineTransition));
    CHECK(s.Issue(s.Move({&MachineTransition, 1}, RelinkStateC, true)) ==
          GraphRelinkIssue::NotArrow);

    // 한쪽이 없어도 그렇다.
    GraphCommandList cut(env.allocator);
    REQUIRE(cut.Disconnect(MachineGraph,
                           MakeEdge(MachineStateA, env.pinOut, MachineTransition, env.pinIn)));
    REQUIRE(cut.Disconnect(MachineGraph,
                           MakeEdge(MachineTransition, env.pinOut, RelinkStateC, env.pinIn)));
    REQUIRE(s.m.Run(cut));
    CHECK(!isLink(MachineTransition));
}

// 시험 도메인의 출력 핀은 옛 간선을 바꾸지 않으므로 도착을 옮길 때 먼저 끊는다.
TEST(GraphRelink_MovesTheTarget) {
    RelinkEnv s;
    REQUIRE(s.ready);
    TestEnv& env = s.tools.env;
    const Array<uint8> before = s.m.Bytes();
    GraphCommandList list(env.allocator);
    REQUIRE(AppendGraphRelink(s.m.mutator.View(),
                              s.Move({&MachineTransition, 1}, RelinkStateC, true), env.allocator,
                              list));
    REQUIRE(list.Size() == 2);
    CHECK(list.View()[0].kind == GraphCommandKind::Disconnect &&
          list.View()[1].kind == GraphCommandKind::Connect);
    auto patch = s.m.Run(list);
    REQUIRE(patch);
    CHECK(
        s.HasEdge(MachineGraph, MakeEdge(MachineTransition, env.pinOut, RelinkStateC, env.pinIn)));
    CHECK(!s.HasEdge(MachineGraph,
                     MakeEdge(MachineTransition, env.pinOut, MachineStateB, env.pinIn)));
    CHECK(FindOwnedGraph(s.m.sample.document, MachineTransition, ConditionRole) != nullptr);
    CHECK(IsValidDocument(env, s.m.sample));
    REQUIRE(s.m.mutator.Undo(TestSource, patch.Value()));
    CHECK(SameBytes(s.m.Bytes(), before));
}

// 입력 핀은 옛 간선을 바꾸므로 출발을 옮기는 것은 Connect 하나다.
TEST(GraphRelink_MovesTheSource) {
    RelinkEnv s;
    REQUIRE(s.ready);
    TestEnv& env = s.tools.env;
    GraphCommandList list(env.allocator);
    REQUIRE(AppendGraphRelink(s.m.mutator.View(),
                              s.Move({&MachineTransition, 1}, MachineAlias, false), env.allocator,
                              list));
    REQUIRE(list.Size() == 1 && list.View()[0].kind == GraphCommandKind::Connect);
    REQUIRE(s.m.Run(list));
    CHECK(
        s.HasEdge(MachineGraph, MakeEdge(MachineAlias, env.pinOut, MachineTransition, env.pinIn)));
    CHECK(!s.HasEdge(MachineGraph,
                     MakeEdge(MachineStateA, env.pinOut, MachineTransition, env.pinIn)));
}

TEST(GraphRelink_RefusesLinks) {
    RelinkEnv s;
    REQUIRE(s.ready);
    TestEnv& env = s.tools.env;
    const Span<const Guid> link{&MachineTransition, 1};
    CHECK(s.Issue(s.Move(link, MachineStateB, true)) == GraphRelinkIssue::SameEnd);
    CHECK(s.Issue(s.Move(link, MachineStateA, false)) == GraphRelinkIssue::SameEnd);
    // 별칭에는 입력이 없다. 없는 노드도 같다.
    CHECK(s.Issue(s.Move(link, MachineAlias, true)) == GraphRelinkIssue::Denied);
    CHECK(s.Issue(s.Move(link, Id(999), true)) == GraphRelinkIssue::Denied);
    CHECK(s.Issue(s.Move({&MachineStateA, 1}, RelinkStateC, true)) == GraphRelinkIssue::NotArrow);
    GraphRelink elsewhere = s.Move(link, RelinkStateC, true);
    elsewhere.graph = Id(999);
    CHECK(s.Issue(elsewhere) == GraphRelinkIssue::NotArrow);

    // 화살표가 다른 연결 노드는 함께 옮길 수 없다.
    GraphCommandList add(env.allocator);
    REQUIRE(
        add.Connect(MachineGraph, MakeEdge(MachineStateB, env.pinOut, RelinkStateC, env.pinIn)));
    REQUIRE(s.m.Run(add));
    Guid other;
    for (const GraphNode& node : GraphById(s.m.sample.document, MachineGraph)->nodes) {
        if (node.type == s.machine.schema.transition && !(node.id == MachineTransition)) {
            other = node.id;
        }
    }

    const Guid mixed[] = {MachineTransition, other};
    CHECK(s.Issue(s.Move(mixed, MachineAlias, false)) == GraphRelinkIssue::NotArrow);
}

TEST(GraphRelink_PlainEdges) {
    RelinkEnv s;
    REQUIRE(s.ready);
    TestEnv& env = s.tools.env;
    const GraphEdge edge = MakeEdge(SampleParamA, env.pinValue, SampleAdd, env.pinA);
    // 찬 입력으로 도착을 옮기면 그 간선이 끊긴다.
    CHECK(s.Issue(s.MoveEdge(edge, PinRef{SampleReroute, env.pinIn}, true)) ==
          GraphRelinkIssue::BreaksOthers);
    CHECK(s.Issue(s.MoveEdge(edge, PinRef{SampleParamA, env.pinValue}, false)) ==
          GraphRelinkIssue::SameEnd);
    CHECK(s.Issue(s.MoveEdge(edge, PinRef{SampleSequence, env.pinThen}, false)) ==
          GraphRelinkIssue::Denied);
    CHECK(s.Issue(s.MoveEdge(MakeEdge(SampleParamB, env.pinValue, SampleAdd, env.pinA),
                             PinRef{SampleParamA, env.pinValue}, false)) ==
          GraphRelinkIssue::NotArrow);

    // 출발은 옮길 수 있다. ParamA의 다른 간선은 그대로다.
    const GraphRelink moved = s.MoveEdge(edge, PinRef{SampleParamB, env.pinValue}, false);
    CHECK(s.Issue(moved) == GraphRelinkIssue::None);
    GraphCommandList list(env.allocator);
    REQUIRE(AppendGraphRelink(s.m.mutator.View(), moved, env.allocator, list));
    CHECK(list.Size() == 1);
    REQUIRE(s.m.Run(list));
    CHECK(s.HasEdge(SampleMain, MakeEdge(SampleParamB, env.pinValue, SampleAdd, env.pinA)));
    CHECK(!s.HasEdge(SampleMain, edge));
    CHECK(s.HasEdge(SampleMain, MakeEdge(SampleParamA, env.pinValue, SampleDynamic, env.pinItem1)));
}

// 할당이 어디서 실패해도 오류만 돌려준다.
TEST(GraphRelink_AllocationFailure) {
    RelinkEnv s;
    REQUIRE(s.ready);
    TestEnv& env = s.tools.env;
    FailFromAllocator failing(env.allocator);
    const GraphRelink relink = s.Move({&MachineTransition, 1}, RelinkStateC, true);
    bool done = false;
    uint64 failures = 0;
    for (uint64 attempt = 1; attempt <= FailureAttemptLimit && !done; ++attempt) {
        GraphCommandList list(env.allocator);
        failing.FailFrom(attempt);
        auto built = AppendGraphRelink(s.m.mutator.View(), relink, failing, list);
        failing.FailFrom(0);
        if (built) {
            done = true;
            CHECK(s.m.Run(list));
        } else {
            ++failures;
            CHECK(built.Error() == ErrorCode::OutOfMemory && list.Size() == 0);
        }
    }

    CHECK(done && failures > 0);
}

} // namespace graph_relink_tests
