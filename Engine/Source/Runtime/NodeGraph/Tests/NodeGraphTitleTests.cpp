#include "NodeGraphTestSupport.h"

#include <NodeGraph/GraphDiagnostic.h>
#include <NodeGraph/GraphNodeTitle.h>
#include <TestSupport/Test.h>

// 노드 제목과 진단 비교의 시험이다(Docs/Design/NodeGraph 11장).
namespace node_graph_title_tests_file {

using namespace rocks;
using namespace rocks::nodegraph;
using namespace nodegraph_test;

namespace {

constexpr Guid DiagnosedAsset{0x5454, 1};
constexpr Guid DiagnosedGraph{0x5454, 2};
constexpr Guid DiagnosedNode{0x5454, 3};

bool AddDiagnostic(GraphDiagnosticList& list, Guid node, StringView message) noexcept {
    return list
        .Add(GraphDiagnosticSeverity::Error, 7, DiagnosedAsset, DiagnosedGraph, node, Name{},
             message)
        .IsOk();
}

} // namespace

// 도메인이 정한 제목, 종류의 메뉴 이름, 종류의 저장 이름 순서다.
TEST(NodeGraph_ReadNodeTitle) {
    TestEnv env;
    String title(env.allocator);
    REQUIRE(title.TryAssign("stale"));
    const GraphNode add = MakeNode(env, SampleAdd, env.typeAdd);
    REQUIRE(ReadGraphNodeTitle(env.registry, env.domain, add, env.allocator, title));
    CHECK(title.View() == "Add");

    const GraphNode unknown = MakeNode(env, SampleAdd, env.Intern("Test.Unregistered"));
    REQUIRE(ReadGraphNodeTitle(env.registry, env.domain, unknown, env.allocator, title));
    CHECK(title.View() == "Test.Unregistered");

    env.schema.nodeTitle = "Named by the domain";
    REQUIRE(ReadGraphNodeTitle(env.registry, env.domain, add, env.allocator, title));
    CHECK(title.View() == "Named by the domain");
}

// 노드와 글과 순서가 같아야 같은 목록이다. 빈 목록끼리는 같다.
TEST(NodeGraph_SameDiagnostics) {
    SystemAllocator allocator;
    GraphDiagnosticList left(allocator);
    GraphDiagnosticList right(allocator);
    CHECK(SameGraphDiagnostics(left, right));
    REQUIRE(AddDiagnostic(left, DiagnosedNode, "first") && AddDiagnostic(left, Guid{}, "second"));
    CHECK(!SameGraphDiagnostics(left, right));
    REQUIRE(AddDiagnostic(right, DiagnosedNode, "first") && AddDiagnostic(right, Guid{}, "second"));
    CHECK(SameGraphDiagnostics(left, right));
    CHECK(SameGraphDiagnostic(left.items[0], right.items[0]));
    CHECK(!SameGraphDiagnostic(left.items[0], right.items[1]));

    GraphDiagnosticList reworded(allocator);
    REQUIRE(AddDiagnostic(reworded, DiagnosedNode, "first") &&
            AddDiagnostic(reworded, Guid{}, "changed"));
    CHECK(!SameGraphDiagnostics(left, reworded));
}

} // namespace node_graph_title_tests_file
