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
    GraphDocument document(env.allocator);
    document.domain = env.domain;
    const GraphReadView view(document, env.registry);
    GraphNodeTitle title(env.allocator);
    REQUIRE(title.name.TryAssign("stale") && title.details.TryAssign("stale"));
    const GraphNode add = MakeNode(env, SampleAdd, env.typeAdd);
    REQUIRE(ReadGraphNodeTitle(view, add, env.allocator, title));
    CHECK(title.name.View() == "Add");
    CHECK(title.details.IsEmpty());

    const GraphNode unknown = MakeNode(env, SampleAdd, env.Intern("Test.Unregistered"));
    REQUIRE(ReadGraphNodeTitle(view, unknown, env.allocator, title));
    CHECK(title.name.View() == "Test.Unregistered");

    env.schema.nodeTitle = "Named by the domain";
    REQUIRE(ReadGraphNodeTitle(view, add, env.allocator, title));
    CHECK(title.name.View() == "Named by the domain");
    CHECK(title.details.IsEmpty());

    // 종류의 이름은 도메인이 정한 제목과 상관없다.
    String type(env.allocator);
    REQUIRE(ReadGraphNodeTypeName(view, add, type));
    CHECK(type.View() == "Add");
    REQUIRE(ReadGraphNodeTypeName(view, unknown, type));
    CHECK(type.View() == "Test.Unregistered");

    env.schema.titleError = ErrorCode::OutOfMemory;
    CHECK(ReadGraphNodeTitle(view, add, env.allocator, title).Error() == ErrorCode::OutOfMemory);
}

// 이름은 한 줄이다. 도메인이 적은 여러 줄 이름의 나머지는 설명 줄 앞에 붙고, 이름이 비면 종류의
// 이름과 설명 줄이 함께 남는다.
TEST(NodeGraph_ReadNodeTitleLines) {
    struct LinesCase {
        StringView name;
        StringView details;
        StringView shownName;
        StringView shownDetails;
    };

    const LinesCase cases[] = {
        {"One", "", "One", ""},
        {"One", "Param (0.5)", "One", "Param (0.5)"},
        {"One\nTwo\nThree", "", "One", "Two\nThree"},
        {"One\r\nTwo", "Three", "One", "Two\nThree"},
        {"One\n", "", "One", ""},
        {"\nTwo", "", "Add", "Two"},
        {"", "Param (0.5)", "Add", "Param (0.5)"},
    };
    TestEnv env;
    GraphDocument document(env.allocator);
    document.domain = env.domain;
    const GraphReadView view(document, env.registry);
    const GraphNode add = MakeNode(env, SampleAdd, env.typeAdd);
    for (const LinesCase& expected : cases) {
        env.schema.nodeTitle = expected.name;
        env.schema.nodeDetails = expected.details;
        GraphNodeTitle title(env.allocator);
        REQUIRE(ReadGraphNodeTitle(view, add, env.allocator, title));
        CHECK(title.name.View() == expected.shownName);
        CHECK(title.details.View() == expected.shownDetails);
    }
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
