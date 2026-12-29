#include <GraphView/GraphFreeSpot.h>

#include <Core/Math/MathUtility.h>
#include <Core/Optional.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphNodeElement.h>
#include <NodeGraph/GraphDocument.h>

namespace rocks::editor {

namespace graph_free_spot {

// 새 노드와 이미 있는 노드 사이의 거리다.
constexpr float SpotGap = 32.0f;
// 아직 재지 않은 노드(새 노드 포함)의 크기로 보는 값이다.
constexpr Vec2 UnmeasuredNodeSize{200, 80};
// 보이는 자리가 꽉 찼을 때 한 번에 비키는 거리와 그 횟수다.
constexpr float SpotStep = 32.0f;
constexpr uint32 MaxSpotSteps = 64;

bool HasNodeNear(const nodegraph::GraphLayout& graph, Vec2 point) noexcept {
    for (const nodegraph::NodeLayout& node : graph.nodes) {
        if (math::Abs(node.position.x - point.x) < SpotStep &&
            math::Abs(node.position.y - point.y) < SpotStep) {
            return true;
        }
    }

    return false;
}

// spot에 새 노드를 두면 겹치는(사이가 SpotGap보다 좁은) 노드의 아래 변이다. 없으면 빈 값이다.
Optional<float> BlockedUntil(const GraphCanvas& canvas, const nodegraph::GraphLayout& graph,
                             Vec2 spot) noexcept {
    for (const nodegraph::NodeLayout& node : graph.nodes) {
        const GraphNodeElement* element = canvas.FindNodeElement(node.node);
        Vec2 size = element != nullptr ? element->Layout().size : Vec2{};
        if (size.x <= 0.0f || size.y <= 0.0f) {
            size = UnmeasuredNodeSize;
        }

        if (spot.x < node.position.x + size.x + SpotGap &&
            node.position.x < spot.x + UnmeasuredNodeSize.x + SpotGap &&
            spot.y < node.position.y + size.y + SpotGap &&
            node.position.y < spot.y + UnmeasuredNodeSize.y + SpotGap) {
            return node.position.y + size.y;
        }
    }

    return {};
}

// start부터 아래로, 다음에는 오른쪽 열로 가며 노드와 겹치지 않는 자리를 찾는다. 새 노드가 end
// 안에 들어가는 자리가 없으면 빈 값이다.
Optional<Vec2> FindVisibleSpot(const GraphCanvas& canvas, const nodegraph::GraphLayout& graph,
                               Vec2 start, Vec2 end) noexcept {
    for (float x = start.x; x + UnmeasuredNodeSize.x <= end.x;
         x += UnmeasuredNodeSize.x + SpotGap) {
        // 막는 노드의 아래로만 가므로 끝난다.
        for (float y = start.y; y + UnmeasuredNodeSize.y <= end.y;) {
            const Optional<float> bottom = BlockedUntil(canvas, graph, {x, y});
            if (!bottom) {
                return Vec2{x, y};
            }

            y = *bottom + SpotGap;
        }
    }

    return {};
}

} // namespace graph_free_spot

Vec2 GraphViewCenter(const GraphCanvas& canvas) noexcept {
    const Vec2 size = canvas.GetGeometry().size;
    return canvas.View().PanelToGraph({size.x * 0.5f, size.y * 0.5f});
}

Vec2 FindFreeNodeSpot(const GraphCanvas& canvas,
                      const nodegraph::GraphDocumentLayout& layout) noexcept {
    using namespace graph_free_spot;
    Vec2 spot = GraphViewCenter(canvas);
    const Vec2 end = canvas.View().PanelToGraph(canvas.GetGeometry().size);
    for (const nodegraph::GraphLayout& graph : layout.graphs) {
        if (graph.graph != canvas.Graph()) {
            continue;
        }

        if (const Optional<Vec2> free = FindVisibleSpot(canvas, graph, spot, end)) {
            return *free;
        }

        for (uint32 step = 0; step < MaxSpotSteps && HasNodeNear(graph, spot); ++step) {
            spot = {spot.x + SpotStep, spot.y + SpotStep};
        }
    }

    return spot;
}

} // namespace rocks::editor
