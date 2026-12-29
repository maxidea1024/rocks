#include "GraphArrowLayer.h"
#include "GraphCaptionLayer.h"
#include "GraphNodeDirty.h"
#include "GraphNodeLayer.h"
#include "GraphViewLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphNodeContentBuilder.h>
#include <GraphView/GraphNodeElement.h>

// 도는 그래프의 상태를 노드에 보이는 부분이다(Docs/Design/NodeGraph 11.4.24절): 투명도, 활동의 글,
// 화살표의 세기, 실행 칸. 연결선의 세기와 툴팁은 GraphCanvasActivity.cpp에 있다.
namespace rocks::editor {

namespace {

// 글을 찾을 때 화면을 넓히는 폭이다(그래프 단위). 노드는 화면 밖에 있고 글만 보일 수 있다. 글의
// 폭의 절반과, 여섯 줄에 말풍선을 더한 높이보다 넓다.
constexpr float GraphCaptionSearchMargin = 200.0f;

// 글이 보일 수 있는 노드를 찾을 자리다(그래프 좌표). 글은 노드의 위에만 있으므로 위로는 넓히지
// 않는다.
Box2<float> CaptionSearchArea(const GraphViewTransform& view, Vec2 panelSize) noexcept {
    Box2<float> area(view.PanelToGraph({0.0f, 0.0f}), view.PanelToGraph(panelSize));
    area.min.x -= GraphCaptionSearchMargin;
    area.max.x += GraphCaptionSearchMargin;
    area.max.y += GraphCaptionSearchMargin;
    return area;
}

// 0에서 1로 자른다. 비유한 값은 0이다.
float ClampActivity(float value) noexcept {
    return value > 0.0f && math::IsFinite(value) ? math::Min(value, 1.0f) : 0.0f;
}

GraphNodeActivity ClampNodeActivity(const GraphNodeActivity& activity) noexcept {
    GraphNodeActivity out;
    out.kind = activity.kind;
    out.caption = activity.caption;
    if (activity.kind == GraphNodeActivityKind::Running) {
        out.level = ClampActivity(activity.level);
        if (activity.progress) {
            out.progress = ClampActivity(*activity.progress);
        }
    }

    return out;
}

} // namespace

float GraphCanvas::NodeOpacity(Guid node, const NodeEntry& entry) const noexcept {
    float opacity = IsFaded(node) ? GraphFadedOpacity : 1.0f;
    if (entry.element->NodeDimmed()) {
        opacity = math::Min(opacity, nodeStyle_.dimmedNodeAlpha);
    }

    if (entry.activity.kind == GraphNodeActivityKind::Idle) {
        opacity = math::Min(opacity, GraphIdleNodeOpacity);
    }

    return opacity;
}

void GraphCanvas::ApplyNodeOpacity(Guid node, NodeEntry& entry) noexcept {
    const float opacity = NodeOpacity(node, entry);
    if (entry.element->GetRenderOpacity() == opacity) {
        return;
    }

    (void)entry.element->SetRenderOpacity(opacity);
    if (captionLayer_.Get() != nullptr) {
        captionLayer_->SetLook(node, entry.activity.level, opacity);
    }
}

bool GraphCanvas::ApplyNodeActivity(Guid node, const GraphNodeActivity& activity,
                                    NodeEntry& entry) noexcept {
    const GraphNodeActivity next = ClampNodeActivity(activity);
    if (next == entry.activity) {
        return false;
    }

    const bool changesCaption = next.caption != entry.activity.caption;
    entry.activity = next;
    hasCaptions_ = hasCaptions_ || next.caption != 0;
    entry.element->SetActivity(next.level, next.progress);
    if (captionLayer_.Get() != nullptr) {
        captionLayer_->SetLook(node, next.level, NodeOpacity(node, entry));
    }

    ApplyNodeOpacity(node, entry);
    return changesCaption;
}

float GraphCanvas::ArrowActivity(const GraphArrowEntry& arrow) const noexcept {
    float level = 0.0f;
    for (const GraphPlacedLink& link : arrow.links) {
        if (const NodeEntry* entry = nodes_.Find(link.node)) {
            level = math::Max(level, entry->activity.level);
        }
    }

    return level;
}

void GraphCanvas::SetNodeActivitySource(const SharedPtr<GraphNodeActivitySource>& source) noexcept {
    activitySource_ = source;
    // 다른 처리기의 번호는 다른 글일 수 있다.
    if (captionLayer_.Get() != nullptr) {
        captionLayer_->ClearCaptions();
    }

    // 앞 처리기의 상태를 남기지 않는다. 새 처리기에 묻지 못해도 그렇다.
    nodes_.ForEach([this](const Guid& id, NodeEntry& entry) noexcept {
        (void)ApplyNodeActivity(id, GraphNodeActivity{}, entry);
    });
    hasCaptions_ = false;
    RefreshNodeActivity();
    RefreshArrowActivity();
    InvalidateArrangement();
}

void GraphCanvas::RefreshNodeActivity() noexcept {
    if (!activitySource_ || model_.Get() == nullptr || nodes_.IsEmpty()) {
        return;
    }

    auto read = model_->Read();
    if (!read) {
        // 읽지 못하는 모델은 배치가 알린다.
        return;
    }

    const nodegraph::GraphReadView view = read.Value().View();
    const nodegraph::Graph* graph = view.FindGraph(nodesGraph_);
    if (graph == nullptr) {
        return;
    }

    // 글이 보이지 않는 노드의 번호만 바뀌면 다시 놓지 않는다. 보기가 바뀌면 배치가 다시 찾는다.
    const bool showsCaptions =
        captionLayer_.Get() != nullptr && view_.Detail() >= GraphDetail::Medium;
    const Box2<float> area = CaptionSearchArea(view_, GetGeometry().size);
    bool changesCaption = false;
    for (const nodegraph::GraphNode& node : graph->nodes) {
        // 아직 만들지 않은 노드에는 채울 때 묻는다.
        NodeEntry* entry = nodes_.Find(node.id);
        if (entry == nullptr ||
            !ApplyNodeActivity(node.id, activitySource_->Activity(node), *entry) ||
            !showsCaptions) {
            continue;
        }

        const Vec2 corner = entry->element->GraphPosition();
        if (Box2<float>(corner, corner + entry->element->Layout().size).Overlaps(area)) {
            captionLayer_->RefreshCaption(node.id, entry->activity.caption, *activitySource_);
            changesCaption = true;
        }
    }

    RefreshArrowActivity();
    if (changesCaption) {
        InvalidateArrangement();
    }
}

void GraphCanvas::RefreshArrowActivity() noexcept {
    if (arrowLayer_.Get() == nullptr) {
        return;
    }

    bool changed = false;
    for (GraphArrowEntry& arrow : arrowLayer_->Arrows()) {
        const float level = ArrowActivity(arrow);
        changed = changed || level != arrow.activity;
        arrow.activity = level;
    }

    if (changed) {
        arrowLayer_->InvalidatePaint();
    }
}

GraphNodeActivity GraphCanvas::NodeActivity(Guid node) const noexcept {
    const NodeEntry* entry = nodes_.Find(node);
    return entry != nullptr ? entry->activity : GraphNodeActivity{};
}

const GraphCaptionLayer* GraphCanvas::CaptionLayer() const noexcept {
    return captionLayer_.Get();
}

Result<void> GraphCanvas::PlaceCaptions(const ui::Geometry& geometry) noexcept {
    if (captionLayer_.Get() == nullptr) {
        return Result<void>::Success();
    }

    captionLayer_->SetView(view_);
    Array<GraphCaptionPlacement>& placements = captionLayer_->Placements();
    placements.Clear();
    if (activitySource_ && hasCaptions_ && view_.Detail() >= GraphDetail::Medium) {
        if (auto found =
                nodeLayer_->CollectNodes(CaptionSearchArea(view_, geometry.size), captionNodes_);
            !found) {
            return found;
        }

        for (const Guid& id : captionNodes_) {
            const NodeEntry* entry = nodes_.Find(id);
            if (entry == nullptr || entry->activity.caption == 0) {
                continue;
            }

            const GraphNodeElement& element = *entry->element;
            GraphCaptionPlacement placement;
            placement.node = id;
            placement.caption = entry->activity.caption;
            placement.level = entry->activity.level;
            placement.opacity = NodeOpacity(id, *entry);
            // 말풍선이 있으면 그 위다.
            placement.anchor =
                element.GraphPosition() + Vec2{element.Layout().size.x * 0.5f,
                                               -element.PaintOverhang().top - nodeStyle_.bubbleGap};
            if (auto added = placements.TryPushBack(placement); !added) {
                return added;
            }
        }
    }

    if (activitySource_) {
        const float scale = MeasuredLayoutScale();
        if (auto placed = captionLayer_->Place(*activitySource_, scale > 0.0f ? scale : 1.0f);
            !placed) {
            return placed;
        }
    }

    return captionLayer_->Arrange(geometry.MakeChild(geometry.size, {}, {}, {}));
}

void GraphCanvas::SetNodeLiveContentSource(
    const SharedPtr<GraphNodeLiveContentSource>& source) noexcept {
    if (source.Get() == liveContentSource_.Get()) {
        return;
    }

    liveContentSource_ = source;
    // 앞 처리기가 만든 것은 버린다. 크기가 같아도 새 처리기의 것을 넣는다.
    nodes_.ForEach([this](const Guid& id, NodeEntry& entry) noexcept {
        if (entry.element->LiveContent() != nullptr || entry.element->Content().liveSize.y > 0.0f) {
            (void)entry.element->SetLiveContent({});
            MarkNodeDirty(id, GraphNodeDirtyFill);
        }
    });
    InvalidateArrangement();
    RefreshNodeLiveContent();
}

void GraphCanvas::RefreshNodeLiveContent() noexcept {
    if (!liveContentSource_ || model_.Get() == nullptr || nodes_.IsEmpty()) {
        return;
    }

    auto read = model_->Read();
    if (!read) {
        return;
    }

    const nodegraph::GraphReadView view = read.Value().View();
    const nodegraph::Graph* graph = view.FindGraph(nodesGraph_);
    if (graph == nullptr) {
        return;
    }

    bool changed = false;
    for (const nodegraph::GraphNode& node : graph->nodes) {
        const NodeEntry* entry = nodes_.Find(node.id);
        if (entry == nullptr) {
            continue;
        }

        const Vec2 size =
            ReadGraphNodeLiveSize(*liveContentSource_, node, entry->element->Content());
        if (!(size == entry->element->Content().liveSize)) {
            changed = true;
            MarkNodeDirty(node.id, GraphNodeDirtyFill);
        }
    }

    if (changed) {
        InvalidateArrangement();
    }
}

void GraphCanvas::FillNodeLiveContent(Guid node, bool shown, GraphNodeElement& element) noexcept {
    if (!shown || !liveContentSource_) {
        (void)element.SetLiveContent({});
        return;
    }

    if (element.LiveContent() != nullptr) {
        return;
    }

    auto made = liveContentSource_->MakeLiveContent(node);
    const Result<void> placed =
        made ? element.SetLiveContent(made.Value()) : Result<void>::Failure(made.Error());
    if (!placed) {
        Log::Warning(LogGraphView,
                     "The live content of graph node {Node} could not be made ({Error})", node,
                     ErrorCodeName(placed.Error()));
    }
}

} // namespace rocks::editor
