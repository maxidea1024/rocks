#include "GraphCommentLayer.h"
#include "GraphCommentRules.h"
#include "GraphLayoutLookup.h"
#include "GraphRenameBox.h"
#include "GraphViewLog.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <GraphView/GraphCanvas.h>
#include <Localization/Loc.h>
#include <NodeGraph/GraphClone.h>
#include <UiCore/KeyEvent.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>

// 주석 하나를 고치는 조작이다(Docs/Design/NodeGraph 11.4.12절 NG6b2): 크기 조절(GD-V94), 이름
// 고치기(GD-V95), 자리별 커서.

namespace rocks::editor {

Result<void> GraphCanvas::CopyComment(Guid comment, nodegraph::CommentBox& out) const noexcept {
    if (model_.Get() == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto read = model_->Read();
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    if (const nodegraph::GraphLayout* layout = FindGraphLayout(read.Value().Layout(), graph_)) {
        for (const nodegraph::CommentBox& candidate : layout->comments) {
            if (candidate.id == comment) {
                return nodegraph::CloneCommentBox(candidate, out);
            }
        }
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

input::MouseCursor GraphCanvas::QueryMouseCursor(Vec2 position) const noexcept {
    // 끄는 동안에는 누른 자리의 커서를 지킨다.
    if (leftGesture_ == LeftGesture::CommentEdgePress ||
        leftGesture_ == LeftGesture::CommentResize) {
        return GraphCommentCursor(resizeZone_);
    }

    const Optional<Vec2> local = Local(position);
    if (!local || leftGesture_ != LeftGesture::None || !EditIdle()) {
        return Element::QueryMouseCursor(position);
    }

    GraphHit hit;
    if (nodeLayer_.Get() == nullptr) {
        return Element::QueryMouseCursor(position);
    }

    if (HitTestNodes(*local, hit)) {
        // 재경유 점 둘레는 끌어 옮기는 자리다(11.4.15절 GD-V121 — 본문 그림이 없어 커서로 알린다).
        return hit.kind == GraphHitKind::Node && RerouteDot(hit.node) != nullptr
                   ? input::MouseCursor::Move
                   : Element::QueryMouseCursor(position);
    }

    if (HitTestArrowEnds(view_.PanelToGraph(*local), hit) ||
        !HitTestComments(view_.PanelToGraph(*local), hit)) {
        return Element::QueryMouseCursor(position);
    }

    return GraphCommentCursor(hit.zone);
}

void GraphCanvas::StartCommentResize() noexcept {
    if (IsReadOnly()) {
        leftGesture_ = LeftGesture::Ended;
        return;
    }

    // 선택은 바꾸지 않는다(UE와 같다).
    const GraphEditResult begun =
        model_->BeginInteraction(Text(Loc("GraphView.ResizeComment", "Resize Comment")), this);
    if (!begun.IsSuccess()) {
        Log::Warning(LogGraphView,
                     "A graph canvas could not start to resize a comment ({Error}, issue {Issue})",
                     ErrorCodeName(begun.error), static_cast<uint32>(begun.issue));
        ResetLeftGesture();
        leftGesture_ = LeftGesture::Ended;
        return;
    }

    leftGesture_ = LeftGesture::CommentResize;
}

void GraphCanvas::UpdateCommentResize(Vec2 graphCursor) noexcept {
    // 밖에서 bracket이 취소됐으면 몸짓을 끝낸다(노드 drag와 같다).
    if (model_.Get() == nullptr || model_->InteractionOwner() != this) {
        ResetLeftGesture();
        leftGesture_ = LeftGesture::Ended;
        return;
    }

    const Box2<float> next =
        ResizeGraphCommentBox(resizeStart_, resizeZone_, graphCursor - grabOffset_);
    if (next.min == resizeBox_.min && next.max == resizeBox_.max) {
        return;
    }

    nodegraph::CommentBox resized(allocator_);
    nodegraph::GraphCommandList list(allocator_);
    Result<void> built = CopyComment(pressNode_, resized);
    if (built) {
        resized.position = next.min;
        resized.size = next.Size();
        built = list.SetComment(graph_, resized);
    }

    if (!built) {
        if (!dragWarned_) {
            dragWarned_ = true;
            Log::Warning(LogGraphView, "A graph canvas could not resize a comment ({Error})",
                         ErrorCodeName(built.Error()));
        }

        return;
    }

    if (SendDragUpdate(list)) {
        resizeBox_ = next;
    }
}

bool GraphCanvas::CanRenameComment() const noexcept {
    return EditIdle() && selection_.IsEmpty() && commentSelection_.Count() == 1;
}

bool GraphCanvas::RenameSelectedComment() noexcept {
    if (!CanRenameComment()) {
        return false;
    }

    Guid only;
    for (const Guid& comment : commentSelection_) {
        only = comment;
    }

    return RenameComment(only);
}

void GraphCanvas::CreateCommentFromKey() noexcept {
    if (CreateComment()) {
        SetRenameSwallowText(CommentRenameBox() != nullptr);
    }
}

ui::EditableTextBox* GraphCanvas::CommentRenameBox() const noexcept {
    return renameComment_ == Guid{} ? nullptr : renameBox_.Get();
}

Result<void> GraphCanvas::MakeCommentRenameBox() noexcept {
    if (renameBox_.Get() != nullptr) {
        return Result<void>::Success();
    }

    auto made = SharedPtr<ui::EditableTextBox>::TryMake(allocator_, allocator_, shaper_, platform_,
                                                        /*multiline*/ true);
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
        this, &GraphCanvas::OnCommentRenameKey));
    // Enter는 위에서 받으므로 남는 확정은 초점 잃음뿐이다. 초점은 이미 다른 곳으로 가는 중이다.
    editor.SetOnTextCommitted(Delegate<void(StringView, ui::TextCommitReason)>::CreateLambda(
        [this](StringView, ui::TextCommitReason) noexcept { CloseCommentRename(true, false); }));
    // 맨 위 자식이다(노드와 연결선이 이름 칸을 가리지 않는다).
    if (auto added = TryAddChild(made.Value()); !added) {
        return added;
    }

    renameBox_ = made.Value();
    return Result<void>::Success();
}

bool GraphCanvas::RenameComment(Guid comment, uint32 user) noexcept {
    if (!EditReady("rename a comment", true, false)) {
        return false;
    }

    if (renameComment_ == comment && !(comment == Guid{})) {
        return true;
    }

    CloseRename(true, false);
    nodegraph::CommentBox current(allocator_);
    Result<void> opened = CopyComment(comment, current);
    ui::Application* app = ui::Application::Find(*this);
    if (opened && app == nullptr) {
        opened = Result<void>::Failure(ErrorCode::NotReady);
    }

    if (opened) {
        opened = MakeCommentRenameBox();
    }

    if (opened) {
        renameFontSize_ = math::Max(static_cast<float>(current.fontSize), 1.0f);
        opened = renameBox_->Editor().SetFontSize(renameFontSize_);
    }

    if (opened) {
        opened = renameText_.TryAssign(current.text.View());
    }

    if (opened) {
        opened = renameBox_->Editor().SetText(current.text.View());
        // 칸을 다시 쓰므로 다른 주석에서 고친 기록이 남지 않게 한다.
        renameBox_->Editor().ClearHistory();
    }

    if (opened) {
        renameComment_ = comment;
        renameUser_ = user;
        SetRenameSwallowText(false);
        renameBox_->SetVisibility(ui::Visibility::Visible);
        InvalidateLayout();
        // 다른 주석을 고치던 칸이면 초점이 옮겨 오지 않아 글을 저절로 고르지 않는다.
        const bool wasFocused = renameBox_->Editor().IsFocused();
        opened = app->SetFocus(user, renameBox_->Editor(), ui::FocusCause::Direct);
        if (opened && wasFocused) {
            renameBox_->Editor().SelectAllText();
        }
    }

    if (!opened) {
        CloseCommentRename(false, false);
        Log::Warning(LogGraphView, "A graph canvas could not rename comment {Comment} ({Error})",
                     comment, ErrorCodeName(opened.Error()));
        return false;
    }

    return true;
}

void GraphCanvas::CloseCommentRename(bool commit, bool returnFocus) noexcept {
    if (renameComment_ == Guid{}) {
        return;
    }

    // 초점 이동과 실행이 이 함수를 다시 부르므로 먼저 닫는다.
    const Guid comment = renameComment_;
    renameComment_ = Guid{};
    String text(allocator_);
    const Result<bool> taken =
        commit ? TakeRenameText(*renameBox_, text) : Result<bool>::Success(false);
    renameBox_->SetVisibility(ui::Visibility::Collapsed);
    InvalidateLayout();
    if (returnFocus) {
        (void)ReturnPinValueFocus(renameUser_);
    }

    if (taken && !taken.Value()) {
        return;
    }

    nodegraph::CommentBox next(allocator_);
    Result<void> renamed = taken ? Result<void>::Success() : Result<void>::Failure(taken.Error());
    if (renamed) {
        renamed = CopyComment(comment, next);
    }

    if (renamed && next.text.View() == text.View()) {
        return;
    }

    nodegraph::GraphCommandList list(allocator_);
    if (renamed) {
        renamed = next.text.TryAssign(text.View());
    }

    if (renamed) {
        renamed = list.SetComment(graph_, next);
    }

    if (!renamed) {
        Log::Warning(LogGraphView,
                     "A graph canvas could not build the new name of comment {Comment} ({Error})",
                     comment, ErrorCodeName(renamed.Error()));
        return;
    }

    // 통지 처리기가 모델을 바꿀 수 있어 쥐고 실행한다.
    const SharedPtr<GraphViewModel> model = model_;
    const GraphEditResult executed =
        model->Execute(list, Text(Loc("GraphView.RenameComment", "Rename Comment")));
    if (!executed.IsSuccess()) {
        Log::Warning(LogGraphView,
                     "A graph canvas could not rename comment {Comment} ({Error}, issue {Issue})",
                     comment, ErrorCodeName(executed.error), static_cast<uint32>(executed.issue));
    }
}

void GraphCanvas::SetRenameSwallowText(bool swallow) noexcept {
    renameSwallowText_ = swallow;
    for (ui::EditableTextBox* box : {renameBox_.Get(), nodeRenameBox_.Get()}) {
        if (box != nullptr) {
            box->Editor().SetInputMethodAllowed(!swallow);
        }
    }
}

Result<bool> GraphCanvas::TakeRenameText(ui::EditableTextBox& box, String& out) noexcept {
    // 캔버스를 누르면 초점이 옮겨지기 전에 여기로 온다. 확정하지 않으면 만들던 글자가 사라진다.
    box.Editor().CommitComposition();
    if (box.Editor().GetText() == renameText_.View()) {
        return Result<bool>::Success(false);
    }

    auto copied = out.TryAssign(box.Editor().GetText());
    return copied ? Result<bool>::Success(true) : Result<bool>::Failure(copied.Error());
}

ui::KeyReply GraphCanvas::OnCommentRenameKey(const ui::KeyEvent& key) noexcept {
    bool swallow = renameSwallowText_;
    const GraphRenameKey read = ReadGraphRenameKey(key, /*multiline*/ true, swallow);
    SetRenameSwallowText(swallow);
    switch (read) {
    case GraphRenameKey::PassOn:
        return ui::KeyReply::Unhandled();
    case GraphRenameKey::Swallow:
        break;
    case GraphRenameKey::Commit:
        CloseCommentRename(true, true);
        break;
    case GraphRenameKey::Cancel:
        CloseCommentRename(false, true);
        break;
    }

    return ui::KeyReply::Handled();
}

Result<void> GraphCanvas::PlaceCommentRename(const ui::Geometry& geometry) noexcept {
    if (renameComment_ == Guid{}) {
        return Result<void>::Success();
    }

    const GraphCommentElement* comment =
        commentLayer_.Get() != nullptr ? commentLayer_->Find(renameComment_) : nullptr;
    if (comment == nullptr) {
        // 고치던 주석이 사라졌다(되돌리기 등). 넣을 곳이 없으므로 버린다.
        CloseCommentRename(false, false);
        return Result<void>::Success();
    }

    // 제목 띠를 덮는다. 축소한 보기에서는 읽을 수 있는 크기를 지킨다.
    const float zoom = view_.Zoom();
    const Vec2 corner = view_.GraphToPanel(comment->Bounds().min);
    const Box2<float> title(corner, {view_.GraphToPanel(comment->Bounds().max).x,
                                     corner.y + comment->TitleHeight() * zoom});
    return ArrangeGraphRenameBox(*renameBox_, geometry, title,
                                 math::Max(zoom, GraphRenameTextPixels / renameFontSize_),
                                 /*overText*/ false);
}

} // namespace rocks::editor
