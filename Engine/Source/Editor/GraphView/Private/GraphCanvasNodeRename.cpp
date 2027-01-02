#include "GraphRenameBox.h"
#include "GraphViewLog.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphDisplayName.h>
#include <GraphView/GraphNodeElement.h>
#include <GraphView/GraphNodeNameText.h>
#include <Localization/Loc.h>
#include <NodeGraph/GraphNodeName.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiCore/KeyEvent.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>

// 노드의 이름을 제자리에서 고친다(Docs/Design/NodeGraph 11.4.21절). 무엇이 이름이고 어떤 이름이
// 바른지는 도메인 schema가 정한다.

namespace rocks::editor {

namespace {

constexpr TextLiteral RenameNodeTitle = Loc("GraphView.RenameNode", "Rename Node");

} // namespace

Result<bool> GraphCanvas::ReadNodeName(Guid node, String& out) const noexcept {
    using Named = Result<bool>;
    if (model_.Get() == nullptr) {
        return Named::Failure(ErrorCode::NotReady);
    }

    auto read = model_->Read();
    if (!read) {
        return Named::Failure(read.Error());
    }

    const nodegraph::GraphReadView view = read.Value().View();
    if (const nodegraph::Graph* graph = view.FindGraph(graph_)) {
        for (const nodegraph::GraphNode& candidate : graph->nodes) {
            if (candidate.id == node) {
                // 접힌 노드의 이름은 그 안의 그래프의 이름이다(UE SubgraphName).
                if (FindCollapsedGraph(view, candidate) != nullptr) {
                    const auto named = out.TryAssign(
                        ReadCollapsedGraphTitle(view, read.Value().Layout(), candidate));
                    return named ? Named::Success(true) : Named::Failure(named.Error());
                }

                return nodegraph::ReadGraphNodeName(view, candidate, allocator_, out);
            }
        }
    }

    return Named::Failure(ErrorCode::NotFound);
}

bool GraphCanvas::HasNodeName(Guid node) const noexcept {
    String name(allocator_);
    const auto named = ReadNodeName(node, name);
    return named && named.Value();
}

bool GraphCanvas::CanRenameNode(Guid node) const noexcept {
    return EditIdle() && HasNodeName(node);
}

bool GraphCanvas::IsOnlySelected(Guid node) const noexcept {
    return commentSelection_.IsEmpty() && selection_.Count() == 1 && selection_.Contains(node);
}

bool GraphCanvas::CanRenameSelection() const noexcept {
    if (commentSelection_.IsEmpty() && selection_.Count() == 1) {
        for (const Guid& only : selection_) {
            return CanRenameNode(only);
        }
    }

    return CanRenameComment();
}

bool GraphCanvas::RenameSelection() noexcept {
    if (!CanRenameSelection()) {
        return false;
    }

    // 칸을 여는 동안 선택이 바뀔 수 있어 id를 먼저 옮긴다.
    Guid node;
    for (const Guid& only : selection_) {
        node = only;
    }

    return node == Guid{} ? RenameSelectedComment() : RenameNode(node);
}

ui::EditableTextBox* GraphCanvas::NodeRenameBox() const noexcept {
    return renameNode_ == Guid{} ? nullptr : nodeRenameBox_.Get();
}

Result<void> GraphCanvas::MakeNodeRenameBox() noexcept {
    if (nodeRenameBox_.Get() != nullptr) {
        return Result<void>::Success();
    }

    auto made = SharedPtr<ui::EditableTextBox>::TryMake(allocator_, allocator_, shaper_, platform_,
                                                        /*multiline*/ false);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (auto ready = made.Value()->Initialize({}, GraphRenameTextPixels); !ready) {
        return ready;
    }

    made.Value()->SetSelectAllTextWhenFocused(true);
    made.Value()->SetVisibility(ui::Visibility::Collapsed);
    ui::EditableText& editor = made.Value()->Editor();
    editor.SetOnKeyPreview(Delegate<ui::KeyReply(const ui::KeyEvent&)>::CreateRaw(
        this, &GraphCanvas::OnNodeRenameKey));
    editor.SetOnTextChanged(Delegate<void(StringView)>::CreateLambda(
        [this](StringView) noexcept { (void)CheckNodeRename(); }));
    // Enter는 위에서 받으므로 남는 확정은 초점 잃음뿐이다. 초점은 이미 다른 곳으로 가는 중이다.
    editor.SetOnTextCommitted(Delegate<void(StringView, ui::TextCommitReason)>::CreateLambda(
        [this](StringView, ui::TextCommitReason) noexcept { CloseNodeRename(true, false); }));
    // 맨 위 자식이다(노드와 연결선이 이름 칸을 가리지 않는다).
    if (auto added = TryAddChild(made.Value()); !added) {
        return added;
    }

    nodeRenameBox_ = made.Value();
    return Result<void>::Success();
}

bool GraphCanvas::RenameNode(Guid node, uint32 user) noexcept {
    CancelNodeRenameTimer();
    if (!EditReady("rename a node", true, false)) {
        return false;
    }

    if (renameNode_ == node && !(node == Guid{})) {
        return true;
    }

    CloseRename(true, false);
    String name(allocator_);
    const auto named = ReadNodeName(node, name);
    if (named && !named.Value()) {
        Log::Info(LogGraphView, "Graph node {Node} has no name that can be edited", node);
        return false;
    }

    Result<void> opened = named ? Result<void>::Success() : Result<void>::Failure(named.Error());
    ui::Application* app = ui::Application::Find(*this);
    if (opened && app == nullptr) {
        opened = Result<void>::Failure(ErrorCode::NotReady);
    }

    if (opened) {
        opened = MakeNodeRenameBox();
    }

    if (opened) {
        renameFontSize_ = math::Max(nodeStyle_.titleFont.size, 1.0f);
        opened = nodeRenameBox_->Editor().SetFontSize(renameFontSize_);
    }

    if (opened) {
        opened = renameText_.TryAssign(name.View());
    }

    if (opened) {
        opened = nodeRenameBox_->Editor().SetText(name.View());
        // 칸을 다시 쓰므로 다른 노드에서 고친 기록이 남지 않게 한다.
        nodeRenameBox_->Editor().ClearHistory();
    }

    if (opened) {
        renameNode_ = node;
        renameUser_ = user;
        SetRenameSwallowText(false);
        nodeRenameBox_->SetVisibility(ui::Visibility::Visible);
        InvalidateLayout();
        // 다른 노드를 고치던 칸이면 초점이 옮겨 오지 않아 글을 저절로 고르지 않는다.
        const bool wasFocused = nodeRenameBox_->Editor().IsFocused();
        opened = app->SetFocus(user, nodeRenameBox_->Editor(), ui::FocusCause::Direct);
        if (opened && wasFocused) {
            nodeRenameBox_->Editor().SelectAllText();
        }
    }

    if (!opened) {
        CloseNodeRename(false, false);
        Log::Warning(LogGraphView, "A graph canvas could not rename node {Node} ({Error})", node,
                     ErrorCodeName(opened.Error()));
        return false;
    }

    return true;
}

Result<nodegraph::NodeNameCheck>
GraphCanvas::BuildNodeRename(Guid node, StringView name,
                             nodegraph::GraphCommandList& out) noexcept {
    using Checked = Result<nodegraph::NodeNameCheck>;
    if (model_.Get() == nullptr) {
        return Checked::Failure(ErrorCode::NotReady);
    }

    auto read = model_->Read();
    if (!read) {
        return Checked::Failure(read.Error());
    }

    const nodegraph::GraphReadView view = read.Value().View();
    const nodegraph::Graph* const graph = view.FindGraph(graph_);
    const nodegraph::GraphNode* const target =
        graph != nullptr ? view.FindNode(*graph, node) : nullptr;
    const nodegraph::Graph* const collapsed =
        target != nullptr ? FindCollapsedGraph(view, *target) : nullptr;
    if (collapsed != nullptr) {
        const StringView trimmed = name.TrimAscii();
        if (trimmed.IsEmpty()) {
            return Checked::Success({.issue = nodegraph::NodeNameIssue::Empty});
        }

        // 겹치는 이름도 된다(이름으로 찾지 않는다).
        if (trimmed == ReadCollapsedGraphTitle(view, read.Value().Layout(), *target)) {
            return Checked::Success({});
        }

        const Result<void> renamed = out.RenameGraph(collapsed->id, trimmed);
        return renamed ? Checked::Success({}) : Checked::Failure(renamed.Error());
    }

    return nodegraph::BuildGraphNodeRename(read.Value().View(), graph_, node, name, allocator_,
                                           out);
}

bool GraphCanvas::CheckNodeRename() noexcept {
    // 칸을 열며 글을 넣을 때도 온다. 지금 이름에는 문제가 없다.
    if (renameNode_ == Guid{}) {
        return true;
    }

    nodegraph::GraphCommandList list(allocator_);
    const auto check = BuildNodeRename(renameNode_, nodeRenameBox_->Editor().GetText(), list);
    if (!check) {
        Log::Warning(LogGraphView,
                     "A graph canvas could not check the new name of node {Node} ({Error})",
                     renameNode_, ErrorCodeName(check.Error()));
        // 확정이 같은 오류를 다시 만나 버린다.
        return true;
    }

    if (auto shown = nodeRenameBox_->SetError(NodeNameIssueText(check.Value())); !shown) {
        Log::Warning(LogGraphView, "A graph canvas could not show a node name issue ({Error})",
                     ErrorCodeName(shown.Error()));
    }

    return check.Value().IsValid();
}

void GraphCanvas::CloseNodeRename(bool commit, bool returnFocus) noexcept {
    if (renameNode_ == Guid{}) {
        return;
    }

    // 초점 이동과 실행이 이 함수를 다시 부르므로 먼저 닫는다.
    const Guid node = renameNode_;
    renameNode_ = Guid{};
    String text(allocator_);
    const Result<bool> taken =
        commit ? TakeRenameText(*nodeRenameBox_, text) : Result<bool>::Success(false);
    nodeRenameBox_->SetVisibility(ui::Visibility::Collapsed);
    if (auto cleared = nodeRenameBox_->SetError(Text{}); !cleared) {
        Log::Warning(LogGraphView, "A graph canvas could not clear a node name issue ({Error})",
                     ErrorCodeName(cleared.Error()));
    }

    InvalidateLayout();
    if (returnFocus) {
        (void)ReturnPinValueFocus(renameUser_);
    }

    if (taken && !taken.Value()) {
        return;
    }

    nodegraph::GraphCommandList list(allocator_);
    const auto check = taken ? BuildNodeRename(node, text.View(), list)
                             : Result<nodegraph::NodeNameCheck>::Failure(taken.Error());
    if (!check) {
        Log::Warning(LogGraphView,
                     "A graph canvas could not build the new name of node {Node} ({Error})", node,
                     ErrorCodeName(check.Error()));
        return;
    }

    // 문제가 있는 이름은 초점을 잃을 때 버린다(UE SInlineEditableTextBlock). 까닭은 칸이 보였다.
    if (!check.Value().IsValid() || list.Size() == 0) {
        return;
    }

    // 통지 처리기가 모델을 바꿀 수 있어 쥐고 실행한다.
    const SharedPtr<GraphViewModel> model = model_;
    const GraphEditResult executed = model->Execute(list, Text(RenameNodeTitle));
    if (!executed.IsSuccess()) {
        Log::Warning(LogGraphView,
                     "A graph canvas could not rename node {Node} ({Error}, issue {Issue})", node,
                     ErrorCodeName(executed.error), static_cast<uint32>(executed.issue));
    }
}

ui::KeyReply GraphCanvas::OnNodeRenameKey(const ui::KeyEvent& key) noexcept {
    bool swallow = renameSwallowText_;
    const GraphRenameKey read = ReadGraphRenameKey(key, /*multiline*/ false, swallow);
    SetRenameSwallowText(swallow);
    switch (read) {
    case GraphRenameKey::PassOn:
        return ui::KeyReply::Unhandled();
    case GraphRenameKey::Swallow:
        break;
    case GraphRenameKey::Commit:
        // 문제가 있으면 까닭을 보인 채 계속 고친다.
        if (CheckNodeRename()) {
            CloseNodeRename(true, true);
        }

        break;
    case GraphRenameKey::Cancel:
        CloseNodeRename(false, true);
        break;
    }

    return ui::KeyReply::Handled();
}

Result<void> GraphCanvas::PlaceNodeRename(const ui::Geometry& geometry) noexcept {
    if (renameNode_ == Guid{}) {
        return Result<void>::Success();
    }

    const GraphNodeElement* node = FindNodeElement(renameNode_);
    if (node == nullptr) {
        // 노드가 사라지면 통지에서 닫는다. 아직 만들지 못했으면 다음 배치에서 놓는다.
        return Result<void>::Success();
    }

    // 제목 글자를 덮고, 제목 줄 끝까지 쓴다.
    const GraphNodeLayout& layout = node->Layout();
    const Vec2 origin = node->GraphPosition();
    const Box2<float> title(
        view_.GraphToPanel(origin + layout.titleText.min),
        view_.GraphToPanel(origin + Vec2{layout.title.max.x, layout.titleText.max.y}));
    return ArrangeGraphRenameBox(*nodeRenameBox_, geometry, title,
                                 math::Max(view_.Zoom(), GraphRenameTextPixels / renameFontSize_),
                                 /*overText*/ true);
}

void GraphCanvas::DropLostNodeRename(const nodegraph::GraphChange& change) noexcept {
    // 배치 안에서는 오류 팝업을 닫을 수 없어(팝업 층이 배치를 도는 중이다) 통지에서 닫는다. 문서를
    // 다시 읽었으면 같은 노드인지 알 수 없다.
    using Kind = nodegraph::GraphChangeKind;
    const bool lost = change.kind == Kind::DocumentReloaded ||
                      (change.graph == graph_ &&
                       (change.kind == Kind::GraphRemoved ||
                        (change.kind == Kind::NodeRemoved && change.node == renameNode_)));
    if (lost) {
        CloseNodeRename(false, RenameFocused());
    }
}

void GraphCanvas::CloseRename(bool commit, bool returnFocus) noexcept {
    CancelNodeRenameTimer();
    // 한 번에 하나만 열려 있다.
    CloseCommentRename(commit, returnFocus);
    CloseNodeRename(commit, returnFocus);
}

bool GraphCanvas::RenameFocused() const noexcept {
    const ui::EditableTextBox* box = CommentRenameBox();
    if (box == nullptr) {
        box = NodeRenameBox();
    }

    return box != nullptr && box->Editor().IsFocused();
}

void GraphCanvas::DetachRename() noexcept {
    renameTimer_.Reset();
    renameComment_ = Guid{};
    renameNode_ = Guid{};
    for (const SharedPtr<ui::EditableTextBox>* box : {&renameBox_, &nodeRenameBox_}) {
        if (box->Get() != nullptr) {
            ui::EditableText& editor = (*box)->Editor();
            editor.SetOnKeyPreview({});
            editor.SetOnTextChanged({});
            editor.SetOnTextCommitted({});
        }
    }
}

void GraphCanvas::RenameNewNode(Span<const Guid> added, uint32 user) noexcept {
    if (!EditIdle()) {
        return;
    }

    for (const Guid& node : added) {
        if (HasNodeName(node)) {
            (void)RenameNode(node, user);
            return;
        }
    }
}

bool GraphCanvas::PressesNodeName(const ui::PointerEvent& event, Guid node,
                                  Vec2 graphPoint) const noexcept {
    if (event.clickCount != 1 || ControlDown(event.userId) || ShiftDown(event.userId) ||
        AltDown(event.userId) || !IsOnlySelected(node)) {
        return false;
    }

    const GraphNodeElement* element = FindNodeElement(node);
    if (element == nullptr ||
        !element->Layout().titleText.Contains(graphPoint - element->GraphPosition())) {
        return false;
    }

    // 초점을 주는 누름은 고르는 누름이다.
    const ui::Application* app = ui::Application::Find(*this);
    return app != nullptr && app->GetFocus(event.userId).Get() == this && CanRenameNode(node);
}

void GraphCanvas::StartNodeRenameTimer(Guid node, uint32 user) noexcept {
    ui::Application* app = ui::Application::Find(*this);
    const SharedPtr<ui::Element> self =
        Parent() != nullptr ? Parent()->FindChild(this) : SharedPtr<ui::Element>{};
    auto timer =
        app != nullptr && self.Get() != nullptr
            ? app->StartTimer(self, ui::InlineEditDoubleSelectDelaySeconds,
                              Delegate<void()>::CreateRaw(this, &GraphCanvas::OnNodeRenameTimer))
            : Result<SharedPtr<ui::UiTimer>>::Failure(ErrorCode::NotReady);
    if (!timer) {
        Log::Warning(LogGraphView, "A graph canvas could not wait to rename node {Node} ({Error})",
                     node, ErrorCodeName(timer.Error()));
        return;
    }

    renameTimer_ = Move(timer.Value());
    timedRenameNode_ = node;
    timedRenameUser_ = user;
}

void GraphCanvas::CancelNodeRenameTimer() noexcept {
    renameTimer_.Reset();
}

void GraphCanvas::OnNodeRenameTimer() noexcept {
    // 되풀이하는 타이머라 먼저 놓는다.
    renameTimer_.Reset();
    const ui::Application* app = ui::Application::Find(*this);
    // 버튼을 아직 누르고 있거나, 그사이 초점이 다른 곳으로 갔으면 열지 않는다.
    if (app == nullptr || app->HasAnyPointerCapture() ||
        app->GetFocus(timedRenameUser_).Get() != this || !IsOnlySelected(timedRenameNode_) ||
        !CanRenameNode(timedRenameNode_)) {
        return;
    }

    (void)RenameNode(timedRenameNode_, timedRenameUser_);
}

} // namespace rocks::editor
