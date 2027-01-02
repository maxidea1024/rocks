#include "NodeGraphTestSupport.h"

#include <Base/InitializerList.h>
#include <NodeGraph/GraphFlatten.h>
#include <TestSupport/Test.h>

// 접힌 그래프 펼치기의 시험이다(Docs/Design/NodeGraph 10.1절, 개정 93): 자기 출력을 자기 입력에
// 이은 접힌 노드는 안쪽 고리로 남고, 접힌 노드와 재경유만으로 된 고리는 지나는 노드 모두의 문제다.
// 다른 문제도 찾은 것을 모두 알린다. 고리가 아닌 연결은 그대로 이어진다.
using namespace rocks;

namespace graph_flatten_tests_file {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;

namespace {

// 그래프 id는 1000 + 번호다. 0번이 주 그래프다.
constexpr uint64 FirstGraph = 1000;

struct FlattenScene {
    explicit FlattenScene(TestEnv& env) noexcept
        : env(env), document(env.allocator), flat(env.allocator), owners(env.allocator),
          problems(env.allocator) {
        Graph main(env.allocator);
        main.id = Id(FirstGraph);
        main.role = GraphRole::Main;
        document.mainGraph = main.id;
        ok = env.ready && document.graphs.TryPushBack(Move(main)).IsOk();
    }

    Name Type(StringView name) noexcept {
        auto type = env.names.TryIntern(name);
        ok = ok && type;
        return type ? type.Value() : Name();
    }

    Name Pin(StringView name) noexcept {
        return Type(name);
    }

    Guid Add(usize graph, uint64 id, Name type) noexcept {
        ok = ok && document.graphs[graph].nodes.TryPushBack(MakeNode(env, Id(id), type)).IsOk();
        return Id(id);
    }

    // 값을 만드는 노드다.
    Guid AddWork(usize graph, uint64 id) noexcept {
        return Add(graph, id, env.typeAdd);
    }

    Guid AddReroute(usize graph, uint64 id) noexcept {
        return Add(graph, id, Type(RerouteNodeTypeName));
    }

    // graph에 접힌 노드 id를 두고 하위 그래프의 번호를 돌려준다. 경계 노드는 id * 10 + 1(입력),
    // id * 10 + 2(출력)다.
    usize AddCollapsed(usize graph, uint64 id) noexcept {
        Graph sub(env.allocator);
        sub.id = Id(FirstGraph + document.graphs.Size());
        sub.role = GraphRole::Collapsed;
        sub.ownerNode = Add(graph, id, Type(CollapsedNodeTypeName));
        ok = ok && document.graphs.TryPushBack(Move(sub)).IsOk();
        const usize made = document.graphs.Size() - 1;
        (void)Add(made, id * 10 + 1, Type(GraphInputNodeTypeName));
        (void)Add(made, id * 10 + 2, Type(GraphOutputNodeTypeName));
        return made;
    }

    void Connect(usize graph, uint64 from, StringView fromPin, uint64 to,
                 StringView toPin) noexcept {
        const GraphEdge edge = MakeEdge(Id(from), Pin(fromPin), Id(to), Pin(toPin));
        ok = ok && document.graphs[graph].edges.TryPushBack(edge).IsOk();
    }

    // 하위 그래프 graph의 경계 핀 key가 받는 간선의 상한이다.
    void Limit(usize graph, bool isInput, StringView key, uint16 maxEdges) noexcept {
        GraphBoundaryPin pin;
        pin.key = Pin(key);
        pin.maxEdges = maxEdges;
        Graph& sub = document.graphs[graph];
        ok = ok && (isInput ? sub.inputs : sub.outputs).TryPushBack(pin).IsOk();
    }

    // 펼친다. 할당 실패가 없어야 한다.
    bool Flatten(FlattenSharedInputs shared = FlattenSharedInputs::Reject) noexcept {
        flat = Graph(env.allocator);
        owners.Clear();
        auto flattened = FlattenCollapsedGraphs(document, document.graphs[0], env.names, flat,
                                                owners, problems, shared);
        return ok && flattened && flattened.Value() == problems.IsEmpty();
    }

    // 펼친 그래프의 간선이 정확히 이것뿐인가(순서는 보지 않는다).
    struct Link {
        uint64 from;
        StringView fromPin;
        uint64 to;
        StringView toPin;
    };

    bool HasOnly(std::initializer_list<Link> expected) noexcept {
        for (const Link& link : expected) {
            usize found = 0;
            for (const GraphEdge& edge : flat.edges) {
                found += edge.fromNode == Id(link.from) && edge.fromPin == Pin(link.fromPin) &&
                                 edge.toNode == Id(link.to) && edge.toPin == Pin(link.toPin)
                             ? 1
                             : 0;
            }

            if (found != 1) {
                return false;
            }
        }

        return flat.edges.Size() == expected.size();
    }

    // 문제가 정확히 kind와 nodes의 것뿐인가. 문제마다 그 노드가 있는 그래프도 맞아야 한다.
    bool ProblemsAre(FlattenProblemKind kind, std::initializer_list<uint64> nodes) noexcept {
        for (const uint64 node : nodes) {
            usize found = 0;
            for (const FlattenProblem& problem : problems) {
                found += problem.kind == kind && problem.node == Id(node) &&
                                 HasNode(problem.graph, problem.node)
                             ? 1
                             : 0;
            }

            if (found != 1) {
                return false;
            }
        }

        return problems.Size() == nodes.size();
    }

    bool HasNode(Guid graph, Guid node) const noexcept {
        for (const Graph& each : document.graphs) {
            for (const GraphNode& item : each.nodes) {
                if (each.id == graph && item.id == node) {
                    return true;
                }
            }
        }

        return false;
    }

    TestEnv& env;
    GraphDocument document;
    Graph flat;
    Array<FlattenedNodeOwner> owners;
    Array<FlattenProblem> problems;
    bool ok = false;
};

} // namespace

// 접힌 노드 5의 안은 in.a → 6 → out.o다. 5.o → 5.a이면 6 → 6이 남는다. 같은 출력을 쓰는 바깥의
// 7도 6에 이어진다.
TEST(NodeGraph_FlattenKeepsSelfLoop) {
    TestEnv env;
    FlattenScene scene(env);
    const usize sub = scene.AddCollapsed(0, 5);
    (void)scene.AddWork(sub, 6);
    (void)scene.AddWork(0, 7);
    scene.Connect(sub, 51, "a", 6, "A");
    scene.Connect(sub, 6, "Result", 52, "o");
    scene.Connect(0, 5, "o", 5, "a");
    scene.Connect(0, 5, "o", 7, "A");
    REQUIRE(scene.Flatten());
    CHECK(scene.problems.IsEmpty());
    CHECK(scene.HasOnly({{6, "Result", 6, "A"}, {6, "Result", 7, "A"}}));
}

// 접힌 노드를 두 번 거쳐 돌아온다: 안은 6 → out.o, in.b → out.p, in.a → 6이고 바깥은 5.o → 5.b,
// 5.p → 5.a다.
TEST(NodeGraph_FlattenFollowsOutputThroughItself) {
    TestEnv env;
    FlattenScene scene(env);
    const usize sub = scene.AddCollapsed(0, 5);
    (void)scene.AddWork(sub, 6);
    scene.Connect(sub, 6, "Result", 52, "o");
    scene.Connect(sub, 51, "b", 52, "p");
    scene.Connect(sub, 51, "a", 6, "A");
    scene.Connect(0, 5, "o", 5, "b");
    scene.Connect(0, 5, "p", 5, "a");
    REQUIRE(scene.Flatten());
    CHECK(scene.problems.IsEmpty());
    CHECK(scene.HasOnly({{6, "Result", 6, "A"}}));
}

// 여러 겹: 5 안에 8, 8 안에 9가 있다. 5.o → 5.a의 고리가 9 → 9로 남는다.
TEST(NodeGraph_FlattenKeepsNestedSelfLoop) {
    TestEnv env;
    FlattenScene scene(env);
    const usize outer = scene.AddCollapsed(0, 5);
    const usize inner = scene.AddCollapsed(outer, 8);
    (void)scene.AddWork(inner, 9);
    scene.Connect(outer, 51, "a", 8, "a");
    scene.Connect(outer, 8, "o", 52, "o");
    scene.Connect(inner, 81, "a", 9, "A");
    scene.Connect(inner, 9, "Result", 82, "o");
    scene.Connect(0, 5, "o", 5, "a");
    REQUIRE(scene.Flatten());
    CHECK(scene.problems.IsEmpty());
    CHECK(scene.HasOnly({{9, "Result", 9, "A"}}));
}

// 접힌 노드 둘이 서로 잇는다. 한쪽에만 일하는 노드가 있어도 고리가 남는다.
TEST(NodeGraph_FlattenKeepsLoopOfTwoCollapsedNodes) {
    TestEnv env;
    for (const bool second : {false, true}) {
        FlattenScene scene(env);
        const usize first = scene.AddCollapsed(0, 5);
        (void)scene.AddWork(first, 6);
        scene.Connect(first, 51, "a", 6, "A");
        scene.Connect(first, 6, "Result", 52, "o");
        const usize other = scene.AddCollapsed(0, 8);
        if (second) {
            (void)scene.AddWork(other, 9);
            scene.Connect(other, 81, "a", 9, "A");
            scene.Connect(other, 9, "Result", 82, "o");
        } else {
            scene.Connect(other, 81, "a", 82, "o");
        }

        scene.Connect(0, 5, "o", 8, "a");
        scene.Connect(0, 8, "o", 5, "a");
        REQUIRE(scene.Flatten());
        CHECK(scene.problems.IsEmpty());
        CHECK(second ? scene.HasOnly({{6, "Result", 9, "A"}, {9, "Result", 6, "A"}})
                     : scene.HasOnly({{6, "Result", 6, "A"}}));
    }
}

// 일하는 노드가 없는 고리는 지나는 접힌 노드와 재경유 모두의 문제다. 고리에서 값을 받기만 하는
// 노드(7)와 따로 있는 접힌 노드(20)는 아니다.
TEST(NodeGraph_FlattenReportsEveryNodeOnPassThroughLoop) {
    TestEnv env;
    FlattenScene scene(env);
    const usize first = scene.AddCollapsed(0, 5);
    const usize nested = scene.AddCollapsed(first, 8);
    (void)scene.AddReroute(nested, 9);
    scene.Connect(first, 51, "a", 8, "a");
    scene.Connect(first, 8, "o", 52, "o");
    scene.Connect(nested, 81, "a", 9, "In");
    scene.Connect(nested, 9, "Out", 82, "o");
    const usize second = scene.AddCollapsed(0, 6);
    scene.Connect(second, 61, "a", 62, "o");
    (void)scene.AddWork(0, 7);
    const usize apart = scene.AddCollapsed(0, 20);
    scene.Connect(apart, 201, "a", 202, "o");
    scene.Connect(0, 5, "o", 6, "a");
    scene.Connect(0, 6, "o", 5, "a");
    scene.Connect(0, 6, "o", 7, "A");
    scene.Connect(0, 7, "Result", 20, "a");
    REQUIRE(scene.Flatten());
    CHECK(scene.ProblemsAre(FlattenProblemKind::Loop, {5, 6, 8, 9}));
    CHECK(scene.flat.nodes.IsEmpty() && scene.owners.IsEmpty());
}

// 아무도 쓰지 않는 자기 고리도 조용히 사라지지 않는다.
TEST(NodeGraph_FlattenReportsUnusedPassThroughLoop) {
    TestEnv env;
    FlattenScene scene(env);
    const usize sub = scene.AddCollapsed(0, 5);
    scene.Connect(sub, 51, "a", 52, "o");
    scene.Connect(0, 5, "o", 5, "a");
    REQUIRE(scene.Flatten());
    CHECK(scene.ProblemsAre(FlattenProblemKind::Loop, {5}));
}

// 돌아온 출력에 연결이 없으면 그 출력의 기본값이 안의 입력으로 간다.
TEST(NodeGraph_FlattenSelfLinkUsesOutputDefault) {
    TestEnv env;
    FlattenScene scene(env);
    const usize sub = scene.AddCollapsed(0, 5);
    (void)scene.AddWork(sub, 6);
    scene.Connect(sub, 51, "a", 6, "A");
    scene.Connect(0, 5, "o", 5, "a");
    PinValueEntry value(env.allocator);
    value.pin = scene.Pin("o");
    REQUIRE(value.value.bytes.TryPushBack(42));
    REQUIRE(scene.document.graphs[sub].nodes[1].inputDefaults.TryPushBack(Move(value)));
    REQUIRE(scene.Flatten());
    CHECK(scene.problems.IsEmpty() && scene.HasOnly({}));
    REQUIRE(scene.flat.nodes.Size() == 1);
    const Array<PinValueEntry>& defaults = scene.flat.nodes[0].inputDefaults;
    REQUIRE(defaults.Size() == 1);
    CHECK(defaults[0].pin == scene.Pin("A") && defaults[0].value.bytes.Size() == 1 &&
          defaults[0].value.bytes[0] == 42);
}

// 문제가 여럿이면 모두 알린다. 비활성 노드 둘과, 안에 있는 노드의 입력에 간선 둘이다.
TEST(NodeGraph_FlattenReportsEveryProblem) {
    TestEnv env;
    FlattenScene scene(env);
    const usize first = scene.AddCollapsed(0, 5);
    (void)scene.AddCollapsed(0, 6);
    REQUIRE(scene.ok);
    for (GraphNode& node : scene.document.graphs[0].nodes) {
        node.enableState = NodeEnableState::Disabled;
    }

    REQUIRE(scene.Flatten());
    CHECK(scene.ProblemsAre(FlattenProblemKind::Disabled, {5, 6}));

    (void)scene.AddCollapsed(first, 8);
    (void)scene.AddWork(first, 9);
    scene.Connect(first, 9, "Result", 8, "a");
    scene.Connect(first, 51, "a", 8, "a");
    REQUIRE(scene.Flatten());
    REQUIRE(scene.problems.Size() == 3);
    CHECK(scene.problems[2].kind == FlattenProblemKind::MultipleEdges);
    CHECK(scene.problems[2].node == Id(8) &&
          scene.problems[2].graph == scene.document.graphs[first].id);
    // 다시 부르면 앞의 문제를 지운다.
    for (GraphNode& node : scene.document.graphs[0].nodes) {
        node.enableState = NodeEnableState::Enabled;
    }

    REQUIRE(scene.Flatten());
    CHECK(scene.ProblemsAre(FlattenProblemKind::MultipleEdges, {8}));
}

// 여럿을 받는 경계 입력은 간선마다 안쪽의 받는 핀에 이어진다. 상한을 넘으면 문제다.
TEST(NodeGraph_FlattenLinksEveryEdgeOfASharedInput) {
    TestEnv env;
    FlattenScene scene(env);
    const usize outer = scene.AddCollapsed(0, 5);
    const usize inner = scene.AddCollapsed(outer, 6);
    for (const uint64 work : {1u, 2u, 3u}) {
        (void)scene.AddWork(0, work);
    }

    (void)scene.AddWork(inner, 7);
    (void)scene.AddWork(0, 8);
    scene.Limit(outer, true, "a", 2);
    scene.Limit(inner, true, "b", UnlimitedEdges);
    scene.Connect(0, 1, "Result", 5, "a");
    scene.Connect(0, 2, "Result", 5, "a");
    // 바깥 경계의 둘과 안의 하나를 함께 받는다.
    (void)scene.AddWork(outer, 9);
    scene.Connect(outer, 51, "a", 6, "b");
    scene.Connect(outer, 9, "Result", 6, "b");
    scene.Connect(inner, 61, "b", 7, "A");
    // 그대로 지나는 값도 둘 다 나온다.
    scene.Connect(outer, 51, "a", 52, "o");
    scene.Connect(0, 5, "o", 8, "A");
    REQUIRE(scene.Flatten(FlattenSharedInputs::Link));
    CHECK(scene.problems.IsEmpty());
    CHECK(scene.HasOnly({{1, "Result", 7, "A"},
                         {2, "Result", 7, "A"},
                         {9, "Result", 7, "A"},
                         {1, "Result", 8, "A"},
                         {2, "Result", 8, "A"}}));

    REQUIRE(scene.Flatten());
    CHECK(scene.ProblemsAre(FlattenProblemKind::MultipleEdges, {5, 6}));
    scene.Connect(0, 3, "Result", 5, "a");
    REQUIRE(scene.Flatten(FlattenSharedInputs::Link));
    CHECK(scene.ProblemsAre(FlattenProblemKind::MultipleEdges, {5}));
}

// 경계 출력도 같다. 받지 않는 도메인에서는 하나만 조용히 쓰지 않고 안쪽의 출력 노드에 알린다.
TEST(NodeGraph_FlattenLinksEveryEdgeOfASharedOutput) {
    TestEnv env;
    FlattenScene scene(env);
    const usize sub = scene.AddCollapsed(0, 5);
    (void)scene.AddWork(sub, 1);
    (void)scene.AddWork(sub, 2);
    (void)scene.AddWork(0, 8);
    (void)scene.AddWork(0, 9);
    scene.Limit(sub, false, "o", UnlimitedEdges);
    scene.Connect(sub, 1, "Result", 52, "o");
    scene.Connect(sub, 2, "Result", 52, "o");
    scene.Connect(sub, 51, "a", 52, "o");
    scene.Connect(0, 9, "Result", 5, "a");
    scene.Connect(0, 5, "o", 8, "A");
    REQUIRE(scene.Flatten(FlattenSharedInputs::Link));
    CHECK(scene.HasOnly({{1, "Result", 8, "A"}, {2, "Result", 8, "A"}, {9, "Result", 8, "A"}}));
    REQUIRE(scene.Flatten());
    CHECK(scene.ProblemsAre(FlattenProblemKind::MultipleEdges, {52}));
}

// 같은 값이 두 길로 오면 간선 하나다.
TEST(NodeGraph_FlattenKeepsOneOfEqualEdges) {
    TestEnv env;
    FlattenScene scene(env);
    const usize sub = scene.AddCollapsed(0, 5);
    (void)scene.AddWork(sub, 1);
    (void)scene.AddWork(0, 8);
    scene.Connect(sub, 1, "Result", 52, "o");
    scene.Connect(sub, 1, "Result", 52, "p");
    scene.Connect(0, 5, "o", 8, "A");
    scene.Connect(0, 5, "p", 8, "A");
    REQUIRE(scene.Flatten(FlattenSharedInputs::Link));
    CHECK(scene.HasOnly({{1, "Result", 8, "A"}}));
}

// 여럿을 받는 입력에서는 값이 갈라져 온다. 어느 길이 고리여도 찾고, 고리 사이에 있을 뿐인 재경유는
// 알리지 않는다.
TEST(NodeGraph_FlattenFindsLoopsAmongSharedEdges) {
    TestEnv env;
    FlattenScene scene(env);
    const uint64 loops[] = {5, 6};
    for (const uint64 node : loops) {
        const usize sub = scene.AddCollapsed(0, node);
        scene.Limit(sub, true, "a", UnlimitedEdges);
        scene.Connect(sub, node * 10 + 1, "a", node * 10 + 2, "o");
    }

    (void)scene.AddWork(0, 1);
    (void)scene.AddReroute(0, 3);
    scene.Connect(0, 5, "o", 5, "a");
    scene.Connect(0, 1, "Result", 5, "a");
    scene.Connect(0, 5, "o", 3, "In");
    scene.Connect(0, 3, "Out", 6, "a");
    scene.Connect(0, 6, "o", 6, "a");
    REQUIRE(scene.Flatten(FlattenSharedInputs::Link));
    CHECK(scene.ProblemsAre(FlattenProblemKind::Loop, {5, 6}));

    // 두 접힌 노드가 서로 이은 긴 고리면 재경유도 그 위다.
    scene.Connect(0, 6, "o", 5, "a");
    REQUIRE(scene.Flatten(FlattenSharedInputs::Link));
    CHECK(scene.ProblemsAre(FlattenProblemKind::Loop, {3, 5, 6}));
}

// 서로를 품은 손상 문서는 TooDeep으로 끝난다.
TEST(NodeGraph_FlattenStopsAtEndlessNesting) {
    TestEnv env;
    FlattenScene scene(env);
    const usize sub = scene.AddCollapsed(0, 5);
    (void)scene.Add(sub, 5, scene.Type(CollapsedNodeTypeName));
    REQUIRE(scene.Flatten());
    CHECK(scene.ProblemsAre(FlattenProblemKind::TooDeep, {5}));
}

} // namespace graph_flatten_tests_file
