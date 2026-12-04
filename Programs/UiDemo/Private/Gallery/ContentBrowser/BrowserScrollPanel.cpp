#include "BrowserScrollPanel.h"

#include <Core/Math/MathUtility.h>
#include <UiCore/OsFileDragOperation.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/DragDrop/DropHintPaint.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Scrolling/ScrollBar.h>

namespace rocks::ui::gallery {

BrowserScrollPanel::BrowserScrollPanel(Allocator& allocator) noexcept
    : Element(allocator), allocator_(allocator) {
}

BrowserScrollPanel::~BrowserScrollPanel() noexcept {
    candidateLink_.Detach(*this);
}

void BrowserScrollPanel::OnUiHostServicesChanged() noexcept {
    Element::OnUiHostServicesChanged();
    candidateLink_.Attach(*this);
}

Result<void> BrowserScrollPanel::Initialize(const SharedPtr<Element>& content,
                                            ListView& list) noexcept {
    if (!content || content_ || content->Parent()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 목록을 감싼 가로 스크롤 뷰면 목록 안쪽 막대가 가로로 밀려나므로 바깥 막대를 단다(UE
    // ExternalScrollbar — 38.3절). 목록 그대로면 목록 막대다.
    SharedPtr<ScrollBar> bar;
    if (content.Get() != &list) {
        auto made = SharedPtr<ScrollBar>::TryMake(allocator_, allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        bar = made.Value();
    }

    auto added = TryAddChild(content);
    if (added && bar) {
        added = TryAddChild(bar);
    }

    if (!added) {
        return added;
    }

    content_ = content;
    bar_ = bar;
    list_ = &list;
    if (bar_) {
        list.SetExternalScrollBar(bar_);
    }

    return Result<void>::Success();
}

Vec2 BrowserScrollPanel::ComputeDesiredSize(float) const noexcept {
    return content_ ? content_->GetDesiredSize() : Vec2{};
}

Result<void> BrowserScrollPanel::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!content_ || !list_) {
        return Result<void>::Success();
    }

    // 바깥 막대 칸은 늘 둔다(목록 막대 Reserve와 달리 가로 스크롤 뷰 밖 칸이다).
    const float width = bar_ ? math::Min(geometry.size.x, bar_->GetDesiredSize().x) : 0.0f;
    const Vec2 contentSize{math::Max(0.0f, geometry.size.x - width), geometry.size.y};
    auto arranged =
        content_->ArrangeIfNeeded(geometry.MakeChild(contentSize, {1, 0, 0, 1, 0, 0}, {}, {}));
    if (!arranged || !bar_) {
        return arranged;
    }

    // 손잡이는 목록이 배치 때 맞춘다. 보임은 목록 넘침을 따른다.
    bar_->SetVisibility(list_->IsScrollbarVisible() ? Visibility::Visible : Visibility::Hidden);
    AffineTransform2D inverse;
    if (!geometry.render.TryInverse(inverse)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const Geometry& listGeometry = list_->GetGeometry();
    const float top = inverse.Apply(listGeometry.render.Apply({0, 0})).y;
    return bar_->ArrangeIfNeeded(
        geometry.MakeChild({width, listGeometry.size.y}, {1, 0, 0, 1, contentSize.x, top}, {}, {}));
}

ScrollBar* BrowserScrollPanel::Bar() const noexcept {
    return list_ ? list_->GetScrollBar() : nullptr;
}

void BrowserScrollPanel::SetFileDrop(CanDropFiles&& canDrop, DropFilesHandler&& drop) noexcept {
    canDrop_ = Move(canDrop);
    drop_ = Move(drop);
}

void BrowserScrollPanel::SetDropHintSuppressed(bool suppressed) noexcept {
    if (suppressed_ != suppressed) {
        suppressed_ = suppressed;
        UpdateDropHighlight();
    }
}

DropHintState BrowserScrollPanel::DropHint() const noexcept {
    return shown_;
}

void BrowserScrollPanel::UpdateDropHighlight() noexcept {
    const DropHintState shown = suppressed_ ? DropHintState::None : hint_;
    if (shown != shown_) {
        shown_ = shown;
        InvalidatePaint();
    }
}

void BrowserScrollPanel::SetClearDropFolder(ClearDropFolder&& clear) noexcept {
    clearFolder_ = Move(clear);
}

void BrowserScrollPanel::ClearFolderHighlight() noexcept {
    clearFolder_.ExecuteIfBound();
}

Result<void> BrowserScrollPanel::OnPaintOverlay(PaintList& list, int32 layer) const noexcept {
    // 표시 brush는 앱 스타일 "DropTarget"이다(36.10절 — 후보는 옅게, 활성은 진하게, 거부는 Error).
    if (!list_) {
        return Result<void>::Success();
    }

    return PaintDropHint(list, layer, list_->GetGeometry(), shown_, dropStyle_);
}

void BrowserScrollPanel::ApplyStyles(const UiHostServices& host) noexcept {
    Element::ApplyStyles(host);
    const DropTargetStyle* style = host.FindStyle<DropTargetStyle>("DropTarget");
    const DropTargetStyle& next = style ? *style : DefaultDropTargetStyle();
    if (!(dropStyle_ == next)) {
        dropStyle_ = next;
        // 같은 상태도 새 brush로 다시 그린다.
        InvalidatePaint();
    }
}

bool BrowserScrollPanel::CanAcceptDragCandidate(const DragOperation& operation) const noexcept {
    return operation.IsA<OsFileDragOperation>();
}

void BrowserScrollPanel::OnDropHintChanged(DropHintState state) noexcept {
    hint_ = state;
    UpdateDropHighlight();
}

DragOverReply BrowserScrollPanel::OnDragOver(const DragEvent& event) noexcept {
    if (!event.operation || !event.operation->IsA<OsFileDragOperation>()) {
        return DragOverReply::Unhandled;
    }

    // 폴더 행이 받지 않은 자리다 — 남은 폴더 강조를 지우고 지금 폴더로 놓는다(가상 루트면 거부 —
    // 36.2.2).
    ClearFolderHighlight();
    return canDrop_.IsBound() && canDrop_.Execute() ? DragOverReply::Accept : DragOverReply::Reject;
}

void BrowserScrollPanel::OnDragLeave(const DragEvent&) noexcept {
    ClearFolderHighlight();
}

bool BrowserScrollPanel::OnDrop(const DragEvent& event) noexcept {
    ClearFolderHighlight();
    const auto* files = DragOperationCast<OsFileDragOperation>(event.operation.Get());
    return files && drop_.IsBound() && drop_.Execute(files->Paths());
}

} // namespace rocks::ui::gallery
