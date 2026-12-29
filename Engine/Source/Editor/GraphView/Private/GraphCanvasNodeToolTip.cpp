#include "GraphThumbnail.h"
#include "GraphViewLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphNodeElement.h>
#include <GraphView/GraphNodeForm.h>
#include <GraphView/GraphNodeToolTip.h>
#include <GraphView/GraphPinPresenter.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Popups/ToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

// 노드의 툴팁이다(Docs/Design/NodeGraph 11.4.23절 GD-V174). 내용은 뜰 때 한 번 만든다. 떠 있는 동안
// 문서가 바뀌면 닫고, 포인터가 그대로면 늦춤 뒤에 새 내용으로 다시 뜬다.

namespace rocks::editor {

void GraphCanvas::SetReadOnly(bool isReadOnly) noexcept {
    if (readOnly_ == isReadOnly) {
        return;
    }

    (void)CancelInteraction();
    CloseRename(false, false);
    CloseActionMenu();
    CloseContextMenu();
    readOnly_ = isReadOnly;
    // 노드의 값 편집기와 단추를 다시 정한다.
    RequestNodeRebuild();
}

bool GraphCanvas::IsReadOnly() const noexcept {
    return readOnly_ || model_.Get() == nullptr || model_->IsReadOnly();
}

bool GraphCanvas::OffersNodeToolTip() const noexcept {
    // 핀의 글과 표시한 핀의 판정이 앞선다. 테두리의 툴팁은 노드의 것이다.
    return shaper_ && hoveredNode_ && !hoveredNodeMark_ && !hoveredWire_ && !markTarget_ &&
           pinPresenter_ && pinPresenter_->HasNodeToolTips() &&
           (!hoveredPin_ || BorderNode(hoveredPin_->node) != nullptr);
}

void GraphCanvas::FollowNodeToolTip() noexcept {
    if (toolTipNode_ || OffersNodeToolTip()) {
        UpdateToolTip();
    }
}

void GraphCanvas::RestartNodeToolTip() noexcept {
    if (toolTipNode_) {
        toolTipNode_.Reset();
        UpdateToolTip();
    }
}

void GraphCanvas::ClearNodeThumbnail() noexcept {
    if (const SharedPtr<GraphThumbnail> thumbnail = nodeThumbnail_.Lock()) {
        thumbnail->Clear();
    }

    nodeThumbnail_ = {};
}

Result<SharedPtr<ui::Element>> GraphCanvas::MakeNodeToolTip() noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    // 끄는 동안에는 뜨지 않는다.
    if (!OffersNodeToolTip() || model_.Get() == nullptr || leftGesture_ != LeftGesture::None ||
        panning_) {
        return Made::Failure(ErrorCode::NotReady);
    }

    // 상자가 아닌 노드에는 진단의 글을 볼 띠가 없거나 작다. 처리기가 줄 것이 없어도 진단은 보인다.
    const GraphNodeElement* const element = FindNodeElement(*hoveredNode_);
    const DiagnosticMark* const mark = diagnostics_.Find(*hoveredNode_);
    const bool showsMarkAlone =
        mark != nullptr && element != nullptr && element->Content().form != GraphNodeForm::Box;
    GraphNodeToolTip content(allocator_);
    if (auto described = DescribeHoveredNode(content); !described) {
        if (!showsMarkAlone || described.Error() != ErrorCode::NotFound) {
            return Made::Failure(described.Error());
        }

        content = GraphNodeToolTip(allocator_);
    }

    const ui::ToolTipStyle& style =
        FindStyle<ui::ToolTipStyle>(ui::ToolTipStyleName, ui::DefaultToolTipStyle());
    auto column = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    if (!column) {
        return Made::Failure(column.Error());
    }

    const auto add = [&](const SharedPtr<ui::Element>& part) noexcept {
        ui::StackSlot slot;
        slot.alignment = ui::StackAlignment::Start;
        slot.before = column.Value()->ChildCount() > 0 ? style.lineGap : 0.0f;
        return column.Value()->TryAddSlot(part, slot);
    };
    const auto addText = [&](const Text& text, const ui::TextStyle& look) noexcept {
        if (text.IsEmpty()) {
            return Result<void>::Success();
        }

        auto label = ui::MakeStyledLabel(allocator_, shaper_, text, look.font);
        if (!label) {
            return Result<void>::Failure(label.Error());
        }

        label.Value()->SetColor(look.color);
        auto wrapped = label.Value()->SetLayoutOptions(style.wrapWidth, text::TextAlignment::Left,
                                                       style.wrapWidth > 0.0f);
        return wrapped ? add(SharedPtr<ui::Element>(label.Value())) : Move(wrapped);
    };

    ui::TextStyle warning = style.text;
    warning.color = ui::ColorRef::FromTheme(ui::ThemeSlot::AccentYellow);
    ui::TextStyle error = style.text;
    error.color = ui::ColorRef::FromTheme(ui::ThemeSlot::Error);
    // 진단이 맨 위다.
    Result<void> added = Result<void>::Success();
    if (mark != nullptr) {
        const bool isError = mark->severity == nodegraph::GraphDiagnosticSeverity::Error;
        added = addText(Text::FromValue(mark->message.View()), isError ? error : warning);
    }

    if (added) {
        added = addText(content.title, style.title);
    }

    for (usize index = 0; index < content.lines.Size() && added; ++index) {
        const GraphNodeToolTipLine& line = content.lines[index];
        added = addText(line.text, line.isWarning ? warning : style.text);
    }

    if (added && !(content.thumbnailGraph == Guid{})) {
        auto thumbnail = MakeNodeThumbnail(content);
        if (thumbnail) {
            added = add(SharedPtr<ui::Element>(thumbnail.Value()));
        } else {
            // 그림이 없어도 글은 보인다.
            Log::Warning(LogGraphView,
                         "A graph node tooltip could not show its graph picture ({Error})",
                         ErrorCodeName(thumbnail.Error()));
        }
    }

    if (!added) {
        return Made::Failure(added.Error());
    }

    if (column.Value()->ChildCount() == 0) {
        return Made::Failure(ErrorCode::NotFound);
    }

    auto tip = SharedPtr<ui::ToolTip>::TryMake(allocator_, allocator_);
    if (!tip) {
        return Made::Failure(tip.Error());
    }

    if (auto constructed = tip.Value()->Construct({.content = column.Value()}); !constructed) {
        return Made::Failure(constructed.Error());
    }

    return Made::Success(SharedPtr<ui::Element>(Move(tip.Value())));
}

Result<void> GraphCanvas::DescribeHoveredNode(GraphNodeToolTip& out) noexcept {
    auto read = model_->Read();
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    const nodegraph::GraphReadView view = read.Value().View();
    const nodegraph::Graph* graph = view.FindGraph(graph_);
    const nodegraph::GraphNode* node =
        graph != nullptr ? view.FindNode(*graph, *hoveredNode_) : nullptr;
    if (node == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto described = pinPresenter_->DescribeNodeToolTip(view, *node, out);
    if (!described) {
        Log::Warning(LogGraphView, "A graph node tooltip could not be written ({Error})",
                     ErrorCodeName(described.Error()));
        return Result<void>::Failure(described.Error());
    }

    return described.Value() ? Result<void>::Success() : Result<void>::Failure(ErrorCode::NotFound);
}

Result<SharedPtr<GraphThumbnail>>
GraphCanvas::MakeNodeThumbnail(const GraphNodeToolTip& content) noexcept {
    using Made = Result<SharedPtr<GraphThumbnail>>;
    auto presenter = pinPresenter_->MakeSibling(allocator_);
    if (!presenter) {
        return Made::Failure(presenter.Error());
    }

    auto thumbnail = SharedPtr<GraphThumbnail>::TryMake(allocator_, allocator_);
    if (!thumbnail) {
        return thumbnail;
    }

    GraphThumbnail::Args args;
    args.model = model_;
    args.graph = content.thumbnailGraph;
    args.shaper = shaper_;
    args.visuals = visuals_;
    args.presenter = presenter.Value();
    args.nodeStyle = nodeStyle_;
    args.label = content.thumbnailLabel.Clone();
    if (auto constructed = thumbnail.Value()->Construct(args); !constructed) {
        return Made::Failure(constructed.Error());
    }

    nodeThumbnail_ = WeakPtr<GraphThumbnail>(thumbnail.Value());
    return thumbnail;
}

} // namespace rocks::editor
