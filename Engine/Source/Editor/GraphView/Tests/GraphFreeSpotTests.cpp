#include "GraphCanvasTestBench.h"

#include <Core/Move.h>
#include <GraphView/GraphFreeSpot.h>
#include <GraphView/GraphViewTransform.h>
#include <NodeGraph/GraphDocument.h>
#include <TestSupport/Test.h>

// 포인터의 자리 없이 만드는 노드의 자리다(Docs/Design/NodeGraph 11.4.21절 GD-V164). 배치는 시험이
// 짓는다. 캔버스에 없는 노드라 크기는 흔한 크기(200 x 80)로 본다.
namespace graph_free_spot_tests_file {

using namespace rocks;
using editor::FindFreeNodeSpot;
using editor::GraphViewCenter;
using editor::test::CanvasBench;
using editor::test::CanvasViewport;

namespace {

constexpr uint64 FirstSpotNode = 0x5107;
constexpr Vec2 SpotNodeSize{200, 80};
constexpr float SpotGap = 32.0f;

struct SpotScene {
    SpotScene() noexcept : layout(bench.env.allocator) {
    }

    // 1:1 보기의 빈 배치다.
    bool Make() noexcept {
        if (!bench.Make()) {
            return false;
        }

        bench.canvas->SetView({});
        nodegraph::GraphLayout graph(bench.env.allocator);
        graph.graph = bench.canvas->Graph();
        return bench.Paint() && layout.graphs.TryPushBack(Move(graph)).IsOk();
    }

    bool AddNode(Vec2 position) noexcept {
        nodegraph::NodeLayout node(bench.env.allocator);
        node.node = nodegraph_test::Id(FirstSpotNode + layout.graphs[0].nodes.Size());
        node.position = position;
        return layout.graphs[0].nodes.TryPushBack(Move(node)).IsOk();
    }

    Vec2 Find() const noexcept {
        return FindFreeNodeSpot(*bench.canvas, layout);
    }

    CanvasBench bench;
    nodegraph::GraphDocumentLayout layout;
};

} // namespace

TEST(GraphView_FreeSpotStartsAtTheViewCenter) {
    SpotScene scene;
    REQUIRE(scene.Make());
    const Vec2 center = GraphViewCenter(*scene.bench.canvas);
    const Vec2 expected{CanvasViewport.x * 0.5f, CanvasViewport.y * 0.5f};
    CHECK(center == expected);
    CHECK(scene.Find() == center);

    // 가운데에서 먼 노드와 다른 그래프의 노드는 막지 않는다.
    REQUIRE(scene.AddNode({center.x - SpotNodeSize.x - SpotGap, center.y}));
    CHECK(scene.Find() == center);
    REQUIRE(scene.AddNode(center));
    scene.layout.graphs[0].graph = nodegraph_test::Id(FirstSpotNode - 1);
    CHECK(scene.Find() == center);
}

TEST(GraphView_FreeSpotGoesDownThenRight) {
    SpotScene scene;
    REQUIRE(scene.Make());
    const Vec2 center = GraphViewCenter(*scene.bench.canvas);
    REQUIRE(scene.AddNode(center));
    const Vec2 below{center.x, center.y + SpotNodeSize.y + SpotGap};
    CHECK(scene.Find() == below);

    // 아래가 꽉 차면 오른쪽 열이다. 축소해 가운데의 오른쪽에 두 열이 들어가게 한다.
    editor::GraphViewTransform view;
    view.SetZoomAmount(0.5f);
    scene.bench.canvas->SetView(view);
    REQUIRE(scene.bench.Paint());
    const Vec2 wide = GraphViewCenter(*scene.bench.canvas);
    scene.layout.graphs[0].nodes.Clear();
    for (float y = wide.y; y < wide.y + CanvasViewport.y; y += SpotNodeSize.y + SpotGap) {
        REQUIRE(scene.AddNode({wide.x, y}));
    }

    const Vec2 beside{wide.x + SpotNodeSize.x + SpotGap, wide.y};
    CHECK(scene.Find() == beside);
}

// 보이는 자리가 없으면 가운데에서 조금씩 비킨다. 같은 자리에 겹쳐 놓지 않는다.
TEST(GraphView_FreeSpotStepsAsideWhenTheViewIsFull) {
    SpotScene scene;
    REQUIRE(scene.Make());
    const Vec2 center = GraphViewCenter(*scene.bench.canvas);
    for (float y = center.y; y < CanvasViewport.y; y += SpotNodeSize.y) {
        REQUIRE(scene.AddNode({center.x, y}));
    }

    const Vec2 first = scene.Find();
    CHECK(first != center);
    REQUIRE(scene.AddNode(first));
    const Vec2 second = scene.Find();
    CHECK(second != first && second != center);
}

} // namespace graph_free_spot_tests_file
