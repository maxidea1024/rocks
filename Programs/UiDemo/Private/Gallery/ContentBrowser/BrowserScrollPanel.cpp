#include "BrowserScrollPanel.h"

#include <Core/Math/MathUtility.h>
#include <UiCore/OsFileDragOperation.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Scrolling/ScrollBar.h>

namespace rocks::ui::gallery {

BrowserScrollPanel::BrowserScrollPanel(Allocator& allocator) noexcept
    : Element(allocator), allocator_(allocator) {
}

Result<void> BrowserScrollPanel::Initialize(const SharedPtr<Element>& content,
                                            ListView& list) noexcept {
    if (!content || content_ || content->Parent()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto bar = SharedPtr<ScrollBar>::TryMake(allocator_, allocator_);
    auto highlight = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    if (!bar || !highlight) {
        return Result<void>::Failure(!bar ? bar.Error() : highlight.Error());
    }

    auto added = TryAddChild(content);
    if (added) {
        added = TryAddChild(bar.Value());
    }
    if (added) {
        auto brush = StyleBrush::RoundedBox(LinearColor{0.04f, 0.28f, 0.65f, 0.12f}, 0,
                                            LinearColor{0, 0, 0, 0}, 2);
        brush.outlineColor = ColorRef::FromTheme(ThemeSlot::Primary);
        added = highlight.Value()->SetStyleBrush(brush);
    }
    if (added) {
        highlight.Value()->SetVisibility(Visibility::Collapsed);
        added = TryAddChild(highlight.Value());
    }

    if (!added) {
        return added;
    }

    content_ = content;
    bar_ = bar.Value();
    dropHighlight_ = highlight.Value();
    list_ = &list;
    bar_->SetOnScrolled(Delegate<void(float)>::CreateLambda([this](float offset) noexcept {
        const double extent = list_->MaxScrollOffset() + list_->GetGeometry().size.y;
        (void)list_->SetScrollOffset(static_cast<double>(offset) * extent);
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
    arranged = bar_->ArrangeIfNeeded(
        geometry.MakeChild({width, listGeometry.size.y}, {1, 0, 0, 1, contentSize.x, top}, {}, {}));
    if (arranged && dropHighlight_->GetVisibility() != Visibility::Collapsed) {
        arranged = dropHighlight_->ArrangeIfNeeded(listGeometry);
    }
    return arranged;
}

ScrollBar* BrowserScrollPanel::Bar() const noexcept {
    return bar_.Get();
}

void BrowserScrollPanel::SetOsFileDragOver(bool over) noexcept {
    SetOsFileDragState(over, over);
}

void BrowserScrollPanel::SetOsFileDragState(bool candidate, bool over) noexcept {
    if (!dropHighlight_ || (fileCandidate_ == candidate && fileOver_ == over)) {
        return;
    }
    fileCandidate_ = candidate;
    fileOver_ = over;
    auto brush = StyleBrush::RoundedBox(LinearColor{0.04f, 0.28f, 0.65f, over ? 0.22f : 0.08f}, 0,
                                        LinearColor{0, 0, 0, 0}, over ? 2.0f : 1.0f);
    brush.outlineColor = ColorRef::FromTheme(ThemeSlot::Primary);
    (void)dropHighlight_->SetStyleBrush(brush);
    dropHighlight_->SetVisibility(candidate ? Visibility::HitTestInvisible : Visibility::Collapsed);
}

bool BrowserScrollPanel::IsOsFileDragOver() const noexcept {
    return fileOver_;
}

bool BrowserScrollPanel::CanAcceptDragCandidate(const DragOperation& operation) const noexcept {
    return operation.IsA<OsFileDragOperation>();
}

void BrowserScrollPanel::OnDragCandidateChanged(bool candidate) noexcept {
    SetOsFileDragState(candidate, candidate && fileOver_);
}

} // namespace rocks::ui::gallery
