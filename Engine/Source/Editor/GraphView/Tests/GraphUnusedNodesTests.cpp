#include "GraphCanvasTestBench.h"

#include <GraphView/GraphNodeElement.h>
#include <GraphView/GraphWireLook.h>
#include <TestSupport/Test.h>

// 쓰이지 않는 노드의 그림 시험이다(Docs/Design/MaterialEditor 14.3절 MED89): 비활성 모양과 띠 없음,
// 연결선(통과 핀도), 노드를 다시 만든 뒤, 흐린 노드와 겹칠 때, 모델을 바꿀 때.

using namespace rocks;

namespace graph_unused_nodes_tests_file {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;
using editor::GraphCanvas;
using editor::GraphNodeElement;
using editor::GraphWireLook;
using editor::test::CanvasBench;

namespace {

bool LooksUnused(const GraphCanvas& canvas, Guid node) noexcept {
    const GraphNodeElement* element = canvas.FindNodeElement(node);
    return element != nullptr && canvas.IsUnused(node) && element->Content().disabled &&
           !element->Content().disabledBanner && !element->Layout().hasBanner;
}

bool LooksPlain(const GraphCanvas& canvas, Guid node) noexcept {
    const GraphNodeElement* element = canvas.FindNodeElement(node);
    return element != nullptr && !canvas.IsUnused(node) && !element->Content().disabled &&
           !element->Layout().hasBanner;
}

} // namespace

TEST(GraphView_UnusedNodesLookDisabled) {
    CanvasBench bench;
    REQUIRE(bench.Make());
    GraphCanvas& canvas = *bench.canvas;
    const GraphEdge wire = MakeEdge(SampleReroute, bench.env.pinOut, SampleAdd, bench.env.pinB);
    const Optional<GraphWireLook> before = canvas.PaintedWireLook(wire);
    REQUIRE(before && LooksPlain(canvas, SampleAdd));

    const Guid unused[] = {SampleAdd};
    REQUIRE(canvas.SetUnusedNodes(unused));
    REQUIRE(bench.Paint());
    CHECK(LooksUnused(canvas, SampleAdd));
    CHECK(LooksPlain(canvas, SampleParamA));
    CHECK(canvas.PaintedWireLook(wire)->color == editor::GraphInactiveWireColor);

    // 노드를 다시 만들어도 기억한다.
    canvas.SetPinVisibility(editor::GraphPinVisibility::HideNoConnection);
    REQUIRE(bench.Paint());
    CHECK(LooksUnused(canvas, SampleAdd));

    // 목록에 없는 노드는 되돌아온다.
    const Guid other[] = {SampleParamA, Guid{0x99, 0x99}};
    REQUIRE(canvas.SetUnusedNodes(other));
    REQUIRE(bench.Paint());
    CHECK(LooksPlain(canvas, SampleAdd));
    CHECK(LooksUnused(canvas, SampleParamA));
    CHECK(canvas.PaintedWireLook(wire)->color == before->color);
}

// 끈 노드는 쓰이지 않아도 띠가 남는다. 흐린 노드와는 따로 기억한다.
TEST(GraphView_UnusedNodesKeepOtherStates) {
    CanvasBench bench;
    REQUIRE(bench.Make());
    GraphCanvas& canvas = *bench.canvas;
    const Guid nodes[] = {SampleToggle, SampleAdd};
    REQUIRE(canvas.SetUnusedNodes(nodes));
    const Guid faded[] = {SampleAdd};
    REQUIRE(canvas.SetFadedItems(faded, {}));
    REQUIRE(bench.Paint());
    const GraphNodeElement* toggle = canvas.FindNodeElement(SampleToggle);
    REQUIRE(toggle != nullptr);
    CHECK(toggle->Content().disabledBanner && toggle->Layout().hasBanner);
    // 끈 노드의 통과 핀에 닿은 선은 보통 때 그대로지만, 쓰이지 않으면 함께 흐려진다.
    const GraphEdge passing =
        MakeEdge(SampleAdd, bench.env.pinResult, SampleToggle, bench.env.pinIn);
    const Guid toggleOnly[] = {SampleToggle};
    REQUIRE(canvas.SetFadedItems({}, {}));
    REQUIRE(canvas.SetUnusedNodes({}));
    REQUIRE(bench.Paint());
    const Optional<GraphWireLook> plain = canvas.PaintedWireLook(passing);
    REQUIRE(plain && !(plain->color == editor::GraphInactiveWireColor));
    REQUIRE(canvas.SetUnusedNodes(toggleOnly));
    REQUIRE(bench.Paint());
    CHECK(canvas.PaintedWireLook(passing)->color == editor::GraphInactiveWireColor);
    REQUIRE(canvas.SetUnusedNodes(nodes));
    REQUIRE(canvas.SetFadedItems(faded, {}));
    REQUIRE(bench.Paint());
    const GraphNodeElement* add = canvas.FindNodeElement(SampleAdd);
    REQUIRE(add != nullptr);
    CHECK(add->Content().disabled && add->GetRenderOpacity() == editor::GraphFadedOpacity);

    REQUIRE(canvas.SetFadedItems({}, {}));
    REQUIRE(bench.Paint());
    CHECK(LooksUnused(canvas, SampleAdd) && add->GetRenderOpacity() == 1.0f);

    REQUIRE(canvas.SetUnusedNodes({}));
    REQUIRE(bench.Paint());
    CHECK(LooksPlain(canvas, SampleAdd));
    toggle = canvas.FindNodeElement(SampleToggle);
    REQUIRE(toggle != nullptr);
    CHECK(toggle->Content().disabled && toggle->Layout().hasBanner);
}

TEST(GraphView_UnusedNodesClearWithTheModel) {
    CanvasBench bench;
    REQUIRE(bench.Make());
    GraphCanvas& canvas = *bench.canvas;
    const Guid unused[] = {SampleAdd};
    REQUIRE(canvas.SetUnusedNodes(unused));
    REQUIRE(bench.Paint());
    REQUIRE(canvas.SetModel({}));
    CHECK(!canvas.IsUnused(SampleAdd));
    REQUIRE(canvas.SetModel(bench.model));
    REQUIRE(bench.Paint());
    CHECK(LooksPlain(canvas, SampleAdd));
}

} // namespace graph_unused_nodes_tests_file
