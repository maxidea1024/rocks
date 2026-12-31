#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphLiveCanvas.h"

#include "../Watch/AnimationGraphPoseWatchEye.h"
#include "../Watch/AnimationGraphPoseWatching.h"
#include "AnimationGraphLive.h"
#include "AnimationGraphLiveControl.h"
#include "AnimationGraphSourceWalk.h"

#include <AnimationGraphTools/AnimationGraphSourceMap.h>
#include <Core/Containers/Array.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphNodeContent.h>
#include <GraphView/GraphNodeElement.h>
#include <GraphView/GraphTab.h>
#include <GraphView/GraphTabs.h>
#include <GraphView/GraphViewModel.h>
#include <Localization/Loc.h>
#include <NodeGraph/GraphReadView.h>
#include <UiCore/ColorRef.h>

#include <Base/InitializerList.h>

namespace rocks::editor {

namespace animation_graph_live_canvas {

constexpr TextLiteral PinLinesText = Invariant("{First}\n{Second}");
constexpr TextLiteral OldVersionText =
    Loc("AnimationGraphEditor.Live.OldVersion", "The target runs an older version of this graph",
        {.note = "A warning over an animation graph whose debug target was started before the last "
                 "changes were applied."});

// 고른 동안만 지켜보는 것은 더 옅다(UE).
constexpr float LastingOpacity = 0.9f;
constexpr float TemporaryOpacity = 0.5f;

} // namespace animation_graph_live_canvas

Result<void> AnimationGraphLiveCanvas::Attach(GraphTab& tab, const AnimationGraphLive& live,
                                              AnimationGraphLiveControl& control,
                                              const SharedPtr<AnimationGraphPoseWatching>& watching,
                                              const SharedPtr<ui::TextShaper>& shaper) noexcept {
    auto content = SharedPtr<AnimationGraphLiveContent>::TryMake(allocator_, allocator_);
    if (!content) {
        return Result<void>::Failure(content.Error());
    }

    tab_ = &tab;
    live_ = &live;
    control_ = &control;
    watching_ = watching;
    shown_ = 0;
    shownFrame_ = 0;
    shownWatches_ = watching ? watching->Watches().Revision() : 0;
    hadTarget_ = live.HasTarget();
    content_ = content.Value();
    content_->Start(live, control, shaper);
    GraphCanvas& canvas = *tab.Canvas();
    canvas.SetNodeActivitySource(SharedPtr<GraphNodeActivitySource>(SharedFromThis()));
    canvas.SetWireActivitySource(
        GraphWireActivitySource::CreateRaw(this, &AnimationGraphLiveCanvas::WireActivity));
    canvas.SetPinToolTipSource(
        GraphCanvas::PinToolTipSource::CreateRaw(this, &AnimationGraphLiveCanvas::PinToolTip));
    canvas.SetNodeLiveContentSource(SharedPtr<GraphNodeLiveContentSource>(content_));
    if (watching) {
        canvas.SetNodeMarkSource(SharedPtr<GraphNodeMarkSource>(SharedFromThis()));
    }

    return Result<void>::Success();
}

void AnimationGraphLiveCanvas::Detach() noexcept {
    if (tab_ == nullptr) {
        return;
    }

    GraphCanvas& canvas = *tab_->Canvas();
    tab_ = nullptr;
    live_ = nullptr;
    control_ = nullptr;
    watching_.Reset();
    valuePin_.Reset();
    value_.Reset();
    content_->Stop();
    content_.Reset();
    canvas.SetNodeMarkSource({});
    canvas.SetNodeLiveContentSource({});
    canvas.SetPinToolTipSource({});
    canvas.SetWireActivitySource({});
    canvas.SetNodeActivitySource({});
    if (hasNotice_) {
        hasNotice_ = false;
        canvas.SetNotice(Text());
    }
}

bool AnimationGraphLiveCanvas::AreMarksStale() const noexcept {
    return watching_ && shownWatches_ != watching_->Watches().Revision();
}

bool AnimationGraphLiveCanvas::NeedsRefresh(const GraphTabs& tabs) const noexcept {
    // 노드와 선의 값이 바뀌면 자료의 번호도 바뀐다.
    return tab_ != nullptr && tabs.IsShown(*tab_) &&
           (shown_ != live_->Revision() || shownFrame_ != live_->FrameRevision() ||
            hadTarget_ != live_->HasTarget() || AreMarksStale());
}

void AnimationGraphLiveCanvas::Refresh(const GraphTabs& tabs) noexcept {
    if (!NeedsRefresh(tabs)) {
        return;
    }

    GraphCanvas& canvas = *tab_->Canvas();
    if (AreMarksStale()) {
        shownWatches_ = watching_->Watches().Revision();
        canvas.RefreshNodeMarks();
    }

    if (hadTarget_ != live_->HasTarget()) {
        hadTarget_ = live_->HasTarget();
        canvas.RefreshNodeLiveContent();
    }

    if (shown_ != live_->Revision()) {
        shown_ = live_->Revision();
        canvas.RefreshNodeActivity();
        canvas.RefreshWireActivity();
    }

    shownFrame_ = live_->FrameRevision();
    content_->Refresh();
    canvas.RefreshPinToolTip();
    if (const bool isOld = control_->IsTargetOlder(); isOld != hasNotice_) {
        hasNotice_ = isOld;
        canvas.SetNotice(isOld ? Text(animation_graph_live_canvas::OldVersionText) : Text());
    }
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

GraphNodeMark AnimationGraphLiveCanvas::Mark(Guid node) const noexcept {
    using namespace animation_graph_live_canvas;
    const AnimationGraphPoseWatch* const watch =
        watching_ ? watching_->Watches().Find(node) : nullptr;
    if (watch == nullptr) {
        return {};
    }

    return {.icon = AnimationGraphPoseWatchEyeImage(watch->isVisible),
            .color = ui::ColorRef::Specified(watch->color),
            .opacity = watch->isTemporary ? TemporaryOpacity : LastingOpacity};
}

void AnimationGraphLiveCanvas::Press(Guid node) noexcept {
    const AnimationGraphPoseWatch* const watch =
        watching_ ? watching_->Watches().Find(node) : nullptr;
    if (watch != nullptr) {
        watching_->SetVisible(node, !watch->isVisible);
    }
}

Text AnimationGraphLiveCanvas::ToolTip(Guid) const noexcept {
    return Text(AnimationGraphPoseWatchEyeToolTip);
}

GraphWireActivity
AnimationGraphLiveCanvas::WireActivity(const nodegraph::GraphEdge& edge) noexcept {
    return live_ != nullptr ? live_->Values().WireActivity(edge) : GraphWireActivity{};
}

bool AnimationGraphLiveCanvas::FindPinValue(const GraphPinRef& pin,
                                            Optional<AnimationSourceValue>& value) const noexcept {
    value.Reset();
    const AnimationGraphSourceMap* const map = live_->ShownMap();
    if (map == nullptr) {
        return true;
    }

    const auto read = live_->Model()->Read();
    if (!read) {
        return false;
    }

    const nodegraph::GraphReadView view = read.Value().View();
    const nodegraph::Graph* const graph = view.FindGraph(tab_->Canvas()->Graph());
    if (graph == nullptr) {
        return true;
    }

    nodegraph::GraphEdge edge;
    if (pin.direction == nodegraph::PinDirection::Input) {
        const nodegraph::GraphEdge* const into =
            AnimationGraphSourceWalk::FindInto(view, *graph, pin.node, pin.pin);
        if (into == nullptr) {
            return true;
        }

        edge = *into;
    } else {
        // 재경유 점과 접은 그래프의 출력도 같은 길로 찾는다.
        edge.fromNode = pin.node;
        edge.fromPin = pin.pin;
    }

    AnimationGraphSourceWalk walk(allocator_);
    if (!walk.Build(view)) {
        return false;
    }

    const AnimationGraphSourceWalk::End end = walk.Follow(*graph, edge);
    const AnimationSourceValue* const found =
        end.node != nullptr ? map->FindValue(end.node->id, end.pin) : nullptr;
    if (found != nullptr) {
        value = *found;
    }

    return true;
}

Text AnimationGraphLiveCanvas::PinToolTip(const GraphPinRef& pin) noexcept {
    using namespace animation_graph_live_canvas;
    if (live_ == nullptr || !live_->IsShowing()) {
        return {};
    }

    if (!valuePin_ || !(*valuePin_ == pin) || valuePlan_ != live_->PlanRevision()) {
        valuePin_.Reset();
        if (!FindPinValue(pin, value_)) {
            // 다음 프레임에 다시 읽는다.
            return {};
        }

        valuePin_ = pin;
        valuePlan_ = live_->PlanRevision();
    }

    if (!value_) {
        return {};
    }

    Text shown = control_->DescribeValue(*value_);
    const GraphNodeElement* const node = tab_->Canvas()->FindNodeElement(pin.node);
    if (shown.IsEmpty() || node == nullptr) {
        return shown;
    }

    const bool isInput = pin.direction == nodegraph::PinDirection::Input;
    const Array<GraphNodePinContent>& pins =
        isInput ? node->Content().inputs : node->Content().outputs;
    for (const GraphNodePinContent& content : pins) {
        if (content.key == pin.pin && !content.toolTip.IsEmpty()) {
            return Text::Format(PinLinesText, {{"First", content.toolTip}, {"Second", shown}});
        }
    }

    return shown;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
