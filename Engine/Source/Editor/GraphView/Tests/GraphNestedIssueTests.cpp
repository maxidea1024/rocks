#include "GraphNavigationTestBench.h"

#include <GraphView/GraphNodeElement.h>
#include <TestSupport/Test.h>
#include <UiFramework/Controls/Image.h>

// 하위 그래프 안의 진단을 주인 노드에 표시하는 시험이다(Docs/Design/NodeGraph 11.4.20절 GD-V159).

using namespace rocks;

namespace graph_nested_issue_tests_file {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;
using editor::ComputeGraphNodeLayout;
using editor::GraphNodeElement;
using editor::GraphNodeLayout;
using editor::GraphNodeLayoutInput;
using editor::GraphNodeStyle;
using editor::test::NavigationBench;

namespace {

GraphDiagnostic MakeIssue(Allocator& allocator, Guid graph, Guid node,
                          GraphDiagnosticSeverity severity) noexcept {
    GraphDiagnostic diagnostic(allocator);
    diagnostic.graph = graph;
    diagnostic.node = node;
    diagnostic.severity = severity;
    (void)diagnostic.message.TryAssign("Broken");
    return diagnostic;
}

// 노드에 보이는 진단 그림이다. 없으면 null이다.
const ui::Image* NestedImage(const GraphNodeElement& node) noexcept {
    for (usize index = 0; index < node.ChildCount(); ++index) {
        const ui::Element* child = node.ChildAt(index);
        if (child != nullptr && child->IsA<ui::Image>()) {
            return &ui::StaticElementCast<ui::Image>(*child);
        }
    }

    return nullptr;
}

// 화면의 노드가 안쪽 진단을 count개, severity로 보이는지다.
bool ShowsNested(NavigationBench& test, Guid node, uint32 count,
                 GraphDiagnosticSeverity severity) noexcept {
    const GraphNodeElement* element = test.Canvas().FindNodeElement(node);
    if (element == nullptr || element->Content().nestedIssueCount != count ||
        element->Layout().hasNestedIssue != (count > 0)) {
        return false;
    }

    const ui::Image* image = NestedImage(*element);
    if (count == 0) {
        return image == nullptr;
    }

    const GraphNodeStyle style;
    return image != nullptr && image->HasToolTip() &&
           element->Content().nestedIssueSeverity == severity &&
           image->GetBrush().tint == (severity == GraphDiagnosticSeverity::Error
                                          ? style.errorRowColor
                                          : style.warningRowColor);
}

} // namespace

// 가진 그래프의 진단은 위의 주인 노드마다 더해지고 심한 것이 이긴다. 자기 진단과 따로 보인다.
TEST(GraphView_NestedIssuesReachEveryOwner) {
    constexpr GraphDiagnosticSeverity Warning = GraphDiagnosticSeverity::Warning;
    constexpr GraphDiagnosticSeverity Error = GraphDiagnosticSeverity::Error;
    NavigationBench test;
    REQUIRE(test.ok);
    Allocator& allocator = test.bench.env.allocator;
    CHECK(ShowsNested(test, MachineHost, 0, Warning));

    const GraphDiagnostic issues[] = {
        MakeIssue(allocator, MachineFold, MachineFoldAdd, Error),
        MakeIssue(allocator, MachineGraphA, MachineOutputA, Warning),
        MakeIssue(allocator, MachineCondition, MachineConditionOutput, Warning),
        MakeIssue(allocator, SampleMain, MachineHost, Warning),
        // 문서에 없는 노드와 Info는 세지 않는다.
        MakeIssue(allocator, MachineFold, Id(9999), Error),
        MakeIssue(allocator, MachineFold, MachineFoldInput, GraphDiagnosticSeverity::Info)};
    REQUIRE(test.Canvas().SetDiagnostics(issues) && test.bench.Paint());
    CHECK(ShowsNested(test, MachineHost, 3, Error));
    CHECK(ShowsNested(test, SampleCollapsedNode, 0, Warning));
    const GraphNodeElement* host = test.Canvas().FindNodeElement(MachineHost);
    String toolTip(allocator);
    REQUIRE(NestedImage(*host) != nullptr && NestedImage(*host)->GetToolTipText(toolTip));
    CHECK(toolTip.View() == "3 problems inside");
    CHECK(host->Content().marked && host->Content().markSeverity == Warning);
    CHECK(host->Layout().hasError);

    // 다른 그래프로 옮겨도 그 그래프의 주인 노드에 보인다.
    REQUIRE(test.navigator.Open(MachineGraph) && test.bench.Paint());
    CHECK(ShowsNested(test, MachineStateA, 2, Error));
    CHECK(ShowsNested(test, MachineTransition, 1, Warning));
    CHECK(ShowsNested(test, MachineStateB, 0, Warning));
    CHECK(!test.Canvas().FindNodeElement(MachineStateA)->Content().marked);

    REQUIRE(test.Canvas().SetDiagnostics({}) && test.bench.Paint());
    CHECK(ShowsNested(test, MachineStateA, 0, Warning));
}

// 안쪽 노드가 사라지거나 돌아오면 다시 센다. 보이지 않는 그래프의 변경도 본다.
TEST(GraphView_NestedIssuesFollowTheDocument) {
    constexpr GraphDiagnosticSeverity Error = GraphDiagnosticSeverity::Error;
    NavigationBench test;
    REQUIRE(test.ok);
    const GraphDiagnostic issues[] = {
        MakeIssue(test.bench.env.allocator, MachineFold, MachineFoldAdd, Error)};
    REQUIRE(test.Canvas().SetDiagnostics(issues) && test.bench.Paint());
    CHECK(ShowsNested(test, MachineHost, 1, Error));
    REQUIRE(test.RemoveNode(MachineGraphA, MachineFoldNode));
    CHECK(ShowsNested(test, MachineHost, 0, Error));
    REQUIRE(test.bench.model->Undo().IsSuccess() && test.bench.Paint());
    CHECK(ShowsNested(test, MachineHost, 1, Error));

    REQUIRE(test.Canvas().SetModel(test.bench.model) && test.bench.Paint());
    CHECK(ShowsNested(test, MachineHost, 0, Error));
}

// 그림은 제목 단추들의 왼쪽 자리에 있고 노드가 그만큼 넓어진다.
TEST(GraphView_NestedIssueLayout) {
    const GraphNodeStyle style;
    SystemAllocator allocator;
    GraphNodeLayoutInput input;
    input.titleSize = Vec2{200, 12};
    input.menuButton = true;
    GraphNodeLayout plain(allocator);
    REQUIRE(ComputeGraphNodeLayout(style, input, plain));
    CHECK(!plain.hasNestedIssue);

    input.nestedIssue = true;
    GraphNodeLayout layout(allocator);
    REQUIRE(ComputeGraphNodeLayout(style, input, layout));
    REQUIRE(layout.hasNestedIssue);
    CHECK(layout.nestedIssue.Size() == Vec2(style.nestedIssueIconSize, style.nestedIssueIconSize));
    CHECK(layout.nestedIssue.max.x <= layout.menuButton.min.x);
    CHECK(layout.nestedIssue.min.x >= layout.titleText.max.x);
    CHECK(layout.size.x > plain.size.x && layout.size.y == plain.size.y);
}

} // namespace graph_nested_issue_tests_file
