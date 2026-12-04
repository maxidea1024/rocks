#include "BrowserScrollPanel.h"

#include "../../DemoLog.h"

#include <Core/Diagnostics/Log.h>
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

    auto bar = SharedPtr<ScrollBar>::TryMake(allocator_, allocator_);
    if (!bar) {
        return Result<void>::Failure(bar.Error());
    }

    auto added = TryAddChild(content);
    if (added) {
        added = TryAddChild(bar.Value());
    }

    if (!added) {
        return added;
    }

    content_ = content;
    bar_ = bar.Value();
    list_ = &list;
    bar_->SetOnScrolled(Delegate<void(float)>::CreateLambda([this](float offset) noexcept {
        const double extent = list_->MaxScrollOffset() + list_->GetGeometry().size.y;
        if (auto scrolled = list_->SetScrollOffset(static_cast<double>(offset) * extent);
            !scrolled) {
            Log::Warning(LogUiDemo, "The asset view could not scroll ({Error})",
                         ErrorCodeName(scrolled.Error()));
        }
    }));
    return Result<void>::Success();
}

Vec2 BrowserScrollPanel::ComputeDesiredSize(float) const noexcept {
    return content_ ? content_->GetDesiredSize() : Vec2{};
}

Result<void> BrowserScrollPanel::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!content_ || !bar_ || !list_) {
        return Result<void>::Success();
    }

    const float width = math::Min(geometry.size.x, bar_->GetDesiredSize().x);
    const Vec2 contentSize{math::Max(0.0f, geometry.size.x - width), geometry.size.y};
    auto arranged =
        content_->ArrangeIfNeeded(geometry.MakeChild(contentSize, {1, 0, 0, 1, 0, 0}, {}, {}));
    if (!arranged) {
        return arranged;
    }

    const Geometry& listGeometry = list_->GetGeometry();
    const double viewport = listGeometry.size.y;
    const double extent = list_->MaxScrollOffset() + viewport;
    const float thumb = extent > 0 ? static_cast<float>(viewport / extent) : 1.0f;
    const float offset = extent > 0 ? static_cast<float>(list_->ScrollOffset() / extent) : 0.0f;
    auto state = bar_->SetState(offset, thumb);
    if (!state) {
        return state;
    }

    bar_->SetVisibility(list_->MaxScrollOffset() > 0 ? Visibility::Visible : Visibility::Hidden);
    AffineTransform2D inverse;
    if (!geometry.render.TryInverse(inverse)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const float top = inverse.Apply(listGeometry.render.Apply({0, 0})).y;
    return bar_->ArrangeIfNeeded(
        geometry.MakeChild({width, listGeometry.size.y}, {1, 0, 0, 1, contentSize.x, top}, {}, {}));
}

ScrollBar* BrowserScrollPanel::Bar() const noexcept {
    return bar_.Get();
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
