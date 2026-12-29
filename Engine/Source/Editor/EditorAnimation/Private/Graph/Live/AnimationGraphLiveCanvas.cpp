#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphLiveCanvas.h"

#include "AnimationGraphLive.h"

#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphTab.h>
#include <GraphView/GraphTabs.h>

namespace rocks::editor {

void AnimationGraphLiveCanvas::Attach(GraphTab& tab, const AnimationGraphLive& live) noexcept {
    tab_ = &tab;
    live_ = &live;
    shown_ = 0;
    GraphCanvas& canvas = *tab.Canvas();
    canvas.SetNodeActivitySource(SharedPtr<GraphNodeActivitySource>(SharedFromThis()));
    canvas.SetWireActivitySource(
        GraphWireActivitySource::CreateRaw(this, &AnimationGraphLiveCanvas::WireActivity));
}

void AnimationGraphLiveCanvas::Detach() noexcept {
    if (tab_ == nullptr) {
        return;
    }

    GraphCanvas& canvas = *tab_->Canvas();
    tab_ = nullptr;
    live_ = nullptr;
    canvas.SetWireActivitySource({});
    canvas.SetNodeActivitySource({});
}

bool AnimationGraphLiveCanvas::NeedsRefresh(const GraphTabs& tabs) const noexcept {
    return tab_ != nullptr && shown_ != live_->Revision() && tabs.IsShown(*tab_);
}

void AnimationGraphLiveCanvas::Refresh(const GraphTabs& tabs) noexcept {
    if (!NeedsRefresh(tabs)) {
        return;
    }

    shown_ = live_->Revision();
    GraphCanvas& canvas = *tab_->Canvas();
    canvas.RefreshNodeActivity();
    canvas.RefreshWireActivity();
}

GraphNodeActivity
AnimationGraphLiveCanvas::Activity(const nodegraph::GraphNode& node) const noexcept {
    return live_ != nullptr ? live_->Values().Activity(node.id) : GraphNodeActivity{};
}

Result<Text> AnimationGraphLiveCanvas::Caption(Guid node, uint32) const noexcept {
    // 번호를 준 뒤 값이 바뀌었으면 지금 글이다. 다음 갱신이 새 번호를 준다.
    return live_ != nullptr ? live_->Values().Caption(node)
                            : Result<Text>::Failure(ErrorCode::NotFound);
}

GraphWireActivity
AnimationGraphLiveCanvas::WireActivity(const nodegraph::GraphEdge& edge) noexcept {
    return live_ != nullptr ? live_->Values().WireActivity(edge) : GraphWireActivity{};
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
