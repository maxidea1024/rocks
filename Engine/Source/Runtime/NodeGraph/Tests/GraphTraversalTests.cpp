#include "NodeGraphTestSupport.h"

#include <NodeGraph/GraphTraversal.h>
#include <TestSupport/Test.h>

#include <Base/InitializerList.h>

// 연결 순회 시험이다(Docs/Design/NodeGraph 11.4.7절 NG5e2b): 한 걸음·전이적, 위·아래 방향, 순환은
// 한 번, from 노드는 간선으로 닿을 때만(순환·다른 from), 없는 id·끝 없는 간선은 건너뜀.

using namespace rocks;

namespace graph_traversal_tests_file {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;

// 1 → 2 → 3 → 1(순환), 4 → 2, 5는 홀로, 6 → 없는 노드 99.
struct TraversalGraph {
    explicit TraversalGraph(TestEnv& env) noexcept : graph(env.allocator) {
        for (uint64 id = 1; id <= 6; ++id) {
            ok = ok && graph.nodes.TryPushBack(MakeNode(env, Id(id), env.typeAdd));
        }

        const GraphEdge edges[] = {MakeEdge(Id(1), env.pinResult, Id(2), env.pinA),
                                   MakeEdge(Id(2), env.pinResult, Id(3), env.pinA),
                                   MakeEdge(Id(3), env.pinResult, Id(1), env.pinA),
                                   MakeEdge(Id(4), env.pinResult, Id(2), env.pinB),
                                   MakeEdge(Id(6), env.pinResult, Id(99), env.pinA)};
        for (const GraphEdge& edge : edges) {
            ok = ok && graph.edges.TryPushBack(edge);
        }
    }

    Graph graph;
    bool ok = true;
};

bool Same(const Array<Guid>& got, std::initializer_list<uint64> expected) noexcept {
    if (got.Size() != expected.size()) {
        return false;
    }

    usize index = 0;
    for (uint64 id : expected) {
        if (!(got[index++] == Id(id))) {
            return false;
        }
    }

    return true;
}

TEST(NodeGraph_TraversalOneStep) {
    TestEnv env;
    REQUIRE(env.ready);
    TraversalGraph fixture(env);
    REQUIRE(fixture.ok);
    Array<Guid> out(env.allocator);
    const Guid two[] = {Id(2)};
    REQUIRE(
        CollectConnectedNodes(fixture.graph, two, PinDirection::Input, false, env.allocator, out));
    CHECK(Same(out, {1, 4}));
    REQUIRE(
        CollectConnectedNodes(fixture.graph, two, PinDirection::Output, false, env.allocator, out));
    CHECK(Same(out, {3}));
    // 다른 from 노드에서 닿은 from 노드도 담는다(4 → 2, 순환 없음).
    const Guid fourTwo[] = {Id(4), Id(2)};
    REQUIRE(CollectConnectedNodes(fixture.graph, fourTwo, PinDirection::Output, false,
                                  env.allocator, out));
    CHECK(Same(out, {2, 3}));
}

TEST(NodeGraph_TraversalTransitiveCycle) {
    TestEnv env;
    REQUIRE(env.ready);
    TraversalGraph fixture(env);
    REQUIRE(fixture.ok);
    Array<Guid> out(env.allocator);
    const Guid two[] = {Id(2)};
    // 위쪽: 2 ← 1, 4; 1 ← 3; 3 ← 2(from 자신 — 순환으로 닿음). 각 한 번.
    REQUIRE(
        CollectConnectedNodes(fixture.graph, two, PinDirection::Input, true, env.allocator, out));
    CHECK(Same(out, {1, 4, 3, 2}));
    // 아래쪽: 2 → 3 → 1 → 2.
    REQUIRE(
        CollectConnectedNodes(fixture.graph, two, PinDirection::Output, true, env.allocator, out));
    CHECK(Same(out, {3, 1, 2}));
    // 4에서 아래쪽 끝까지는 순환 셋이다(4 자신은 닿지 않는다).
    const Guid four[] = {Id(4)};
    REQUIRE(
        CollectConnectedNodes(fixture.graph, four, PinDirection::Output, true, env.allocator, out));
    CHECK(Same(out, {2, 3, 1}));
}

TEST(NodeGraph_TraversalStops) {
    TestEnv env;
    REQUIRE(env.ready);
    TraversalGraph fixture(env);
    REQUIRE(fixture.ok);
    Array<Guid> out(env.allocator);
    const Guid four[] = {Id(4)};
    const Guid three[] = {Id(3), Id(77)};
    // 4 → 2 → 3에서 멈춘다. 멈춘 노드도 담는다.
    REQUIRE(CollectConnectedNodes(fixture.graph, four, PinDirection::Output, true, env.allocator,
                                  out, three));
    CHECK(Same(out, {2, 3}));
    // from에 있어도 나아가지 않는다.
    REQUIRE(CollectConnectedNodes(fixture.graph, three, PinDirection::Output, true, env.allocator,
                                  out, three));
    CHECK(out.IsEmpty());
}

TEST(NodeGraph_TraversalSkipsMissing) {
    TestEnv env;
    REQUIRE(env.ready);
    TraversalGraph fixture(env);
    REQUIRE(fixture.ok);
    Array<Guid> out(env.allocator);
    const Guid starts[] = {Id(5), Id(6), Id(77)};
    REQUIRE(CollectConnectedNodes(fixture.graph, starts, PinDirection::Output, true, env.allocator,
                                  out));
    CHECK(out.IsEmpty());
    REQUIRE(
        CollectConnectedNodes(fixture.graph, {}, PinDirection::Input, true, env.allocator, out));
    CHECK(out.IsEmpty());
}

} // namespace graph_traversal_tests_file
