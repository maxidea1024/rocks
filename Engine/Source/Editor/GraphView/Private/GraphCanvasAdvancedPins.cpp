#include <GraphView/GraphCanvas.h>

#include "GraphLayoutLookup.h"
#include "GraphViewLog.h"

#include <Core/Diagnostics/Log.h>
#include <GraphView/GraphNodeElement.h>
#include <Localization/Loc.h>
#include <NodeGraph/GraphClone.h>
#include <NodeGraph/GraphCommand.h>

// 캔버스의 고급 핀과 본문 펼치기·접기다(Docs/Design/NodeGraph 11.4.11절 ME0c·11.4.17절 — UE
// SGraphNode CreateAdvancedViewArrow·SGraphNodeMaterialBase::OnExpressionPreviewChanged): 화살표
// 단추 바탕과 SetLayout 명령 하나.
namespace rocks::editor {

namespace {

// 편집 제목이다(UE에는 트랜잭션이 없다 — 펼침 여부를 그대로 적는다).
constexpr TextLiteral AdvancedPinsShowTitle =
    Loc("GraphView.AdvancedPins.Show", "Show Advanced Pins");
constexpr TextLiteral AdvancedPinsHideTitle =
    Loc("GraphView.AdvancedPins.Hide", "Hide Advanced Pins");
constexpr TextLiteral NodeBodyShowTitle = Loc("GraphView.NodeBody.Show", "Show Node Preview");
constexpr TextLiteral NodeBodyHideTitle = Loc("GraphView.NodeBody.Hide", "Hide Node Preview");
constexpr TextLiteral NodeBodyLiveTitle =
    Loc("GraphView.NodeBody.EnableLive", "Enable Realtime Preview");
constexpr TextLiteral NodeBodyIdleTitle =
    Loc("GraphView.NodeBody.DisableLive", "Disable Realtime Preview");

const TextLiteral& FoldTitle(GraphNodeFold fold, bool shown) noexcept {
    if (fold == GraphNodeFold::Body) {
        return shown ? NodeBodyShowTitle : NodeBodyHideTitle;
    }

    return shown ? AdvancedPinsShowTitle : AdvancedPinsHideTitle;
}

// 배치가 없는 노드의 기본값도 접힘이다(NodeLayout).
bool FoldShown(const nodegraph::NodeLayout& layout, GraphNodeFold fold) noexcept {
    return fold == GraphNodeFold::Body ? !layout.collapsed : layout.showAdvanced;
}

} // namespace

bool GraphCanvas::SetAdvancedPinsShown(Guid node, bool shown) noexcept {
    return ChangeFold(node, GraphNodeFold::AdvancedPins, Optional<bool>(shown));
}

bool GraphCanvas::SetNodeBodyShown(Guid node, bool shown) noexcept {
    return ChangeFold(node, GraphNodeFold::Body, Optional<bool>(shown));
}

bool GraphCanvas::ChangeFold(Guid node, GraphNodeFold fold, const Optional<bool>& shown) noexcept {
    const GraphNodeElement* element = FindNodeElement(node);
    if (element == nullptr || model_.Get() == nullptr) {
        return false;
    }

    const bool foldable = fold == GraphNodeFold::Body ? element->Content().bodyArrow
                                                      : element->Content().advancedArrow;
    if (!foldable) {
        return false;
    }

    return ChangeNodeLayout(
        node, NodeLayoutChange::CreateLambda([fold, shown](nodegraph::NodeLayout& layout) noexcept {
            const bool current = FoldShown(layout, fold);
            const bool next = shown ? *shown : !current;
            if (next == current) {
                return Optional<TextLiteral>();
            }

            if (fold == GraphNodeFold::Body) {
                layout.collapsed = !next;
            } else {
                layout.showAdvanced = next;
            }

            return Optional<TextLiteral>(FoldTitle(fold, next));
        }));
}

bool GraphCanvas::SetNodeBodyLive(Guid node, bool live) noexcept {
    const GraphNodeElement* element = FindNodeElement(node);
    if (element == nullptr || model_.Get() == nullptr || !element->Content().bodyArrow) {
        return false;
    }

    return ChangeNodeLayout(
        node, NodeLayoutChange::CreateLambda([live](nodegraph::NodeLayout& layout) noexcept {
            if (layout.bodyLive == live) {
                return Optional<TextLiteral>();
            }

            layout.bodyLive = live;
            layout.collapsed = layout.collapsed && !live;
            return Optional<TextLiteral>(live ? NodeBodyLiveTitle : NodeBodyIdleTitle);
        }));
}

bool GraphCanvas::ChangeNodeLayout(Guid node, const NodeLayoutChange& change) noexcept {
    const GraphNodeElement* element = FindNodeElement(node);
    nodegraph::GraphCommandList list(allocator_);
    Optional<TextLiteral> title;
    {
        auto read = model_->Read();
        if (!read) {
            Log::Warning(LogGraphView, "A graph canvas could not read its model ({Error})",
                         ErrorCodeName(read.Error()));
            return false;
        }

        HashMap<Guid, const nodegraph::NodeLayout*> layouts(allocator_);
        if (auto built = BuildNodeLayoutLookup(read.Value().Layout(), graph_, layouts); !built) {
            Log::Warning(LogGraphView,
                         "A graph canvas could not look up node layouts to change a node "
                         "({Error})",
                         ErrorCodeName(built.Error()));
            return false;
        }

        // 같은 상태 판정은 문서 배치로 한다(캔버스 Element는 다음 배치에야 따라온다 — 한 프레임에
        // 두 번 누르면 두 번째는 첫 번째가 바꾼 값을 뒤집는다). 지금 배치를 복사해 바꾼다. 배치가
        // 없는 노드는 기본값과 보이는 자리에서 시작한다.
        const nodegraph::NodeLayout* const* found = layouts.Find(node);
        nodegraph::NodeLayout changed(allocator_);
        if (found != nullptr) {
            if (auto copied = nodegraph::CloneNodeLayout(**found, changed); !copied) {
                Log::Warning(LogGraphView, "A graph canvas could not copy a node layout ({Error})",
                             ErrorCodeName(copied.Error()));
                return false;
            }
        } else {
            changed.position = element->GraphPosition();
        }

        title = change.Execute(changed);
        if (!title) {
            return false;
        }

        changed.node = node;
        if (auto added = list.SetLayout(graph_, node, changed); !added) {
            Log::Warning(LogGraphView,
                         "A graph canvas could not build a node layout change ({Error})",
                         ErrorCodeName(added.Error()));
            return false;
        }
    }

    return ContextEditable() && RunContextCommand(list, Text(*title));
}

bool GraphCanvas::ArrowEditable() const noexcept {
    return model_.Get() != nullptr && !model_->IsReadOnly();
}

bool GraphCanvas::ArrowUnder(Vec2 local, Guid node, GraphNodeFold fold) const noexcept {
    const GraphHit hit = HitTestGraph(local);
    const Optional<GraphNodeFold> under = FoldOfHit(hit.kind);
    return under && *under == fold && hit.node == node;
}

void GraphCanvas::SetArrowLook(const Optional<Guid>& node, GraphNodeFold fold,
                               GraphAdvancedArrowState state) noexcept {
    // 바꿀 수 없는 그래프에는 바탕을 걸지 않는다(누르는 중에 읽기 전용이 되어도 남지 않게).
    const Optional<Guid> target =
        state == GraphAdvancedArrowState::Normal || !ArrowEditable() ? Optional<Guid>() : node;
    if (arrowNode_ && !(target && *target == *arrowNode_ && fold == arrowFold_)) {
        if (NodeEntry* entry = nodes_.Find(*arrowNode_);
            entry != nullptr && entry->element.Get() != nullptr) {
            entry->element->SetFoldArrowState(arrowFold_, GraphAdvancedArrowState::Normal);
        }
    }

    arrowNode_.Reset();
    arrowState_ = GraphAdvancedArrowState::Normal;
    if (!target) {
        return;
    }

    NodeEntry* entry = nodes_.Find(*target);
    if (entry == nullptr || entry->element.Get() == nullptr) {
        return;
    }

    entry->element->SetFoldArrowState(fold, state);
    arrowNode_ = target;
    arrowFold_ = fold;
    arrowState_ = state;
}

void GraphCanvas::RestoreArrowLook() noexcept {
    if (!arrowNode_) {
        return;
    }

    // 다시 채우지 않은 Element는 기억한 바탕을 그대로 가진다(SetContent가 Normal로 되돌린다).
    const NodeEntry* entry = nodes_.Find(*arrowNode_);
    const bool kept = entry != nullptr && entry->element.Get() != nullptr &&
                      entry->element->FoldArrowState(arrowFold_) == arrowState_;
    if (kept && ArrowEditable()) {
        return;
    }

    const Guid node = *arrowNode_;
    const GraphNodeFold fold = arrowFold_;
    const bool pressed =
        leftGesture_ == LeftGesture::ArrowPress && arrowState_ == GraphAdvancedArrowState::Pressed;
    ClearArrowLook();
    if (pressed) {
        SetArrowLook(node, fold, GraphAdvancedArrowState::Pressed);
    }
}

void GraphCanvas::FillNodeBody(Guid node, bool shown, GraphNodeElement& element) noexcept {
    if (!shown || !bodySource_) {
        (void)element.SetBody({});
        return;
    }

    if (element.Body() != nullptr) {
        return;
    }

    auto made = bodySource_->MakeBody(node);
    const Result<void> placed =
        made ? element.SetBody(made.Value()) : Result<void>::Failure(made.Error());
    if (!placed) {
        Log::Warning(LogGraphView, "The preview of graph node {Node} could not be made ({Error})",
                     node, ErrorCodeName(placed.Error()));
    }
}

} // namespace rocks::editor
