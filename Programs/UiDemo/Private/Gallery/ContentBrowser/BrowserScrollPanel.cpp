#include "BrowserScrollPanel.h"

#include "../../DemoLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <UiCore/OsFileDragOperation.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Scrolling/ScrollBar.h>

namespace rocks::ui::gallery {

namespace {

// OS 파일 드롭 강조다(후보는 옅게, 활성은 진하게 — 테마 Primary).
constexpr float DropCandidateFillOpacity = 0.08f;
constexpr float DropActiveFillOpacity = 0.22f;
constexpr float DropCandidateOutline = 1.0f;
constexpr float DropActiveOutline = 2.0f;

} // namespace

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
    auto highlight = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    if (!bar || !highlight) {
        return Result<void>::Failure(!bar ? bar.Error() : highlight.Error());
    }

    auto added = TryAddChild(content);
    if (added) {
        added = TryAddChild(bar.Value());
    }

    if (added) {
        added = highlight.Value()->SetStyleBrush(StyleBrush::None());
    }

    if (added) {
        highlight.Value()->SetVisibility(Visibility::HitTestInvisible);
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
    arranged = bar_->ArrangeIfNeeded(
        geometry.MakeChild({width, listGeometry.size.y}, {1, 0, 0, 1, contentSize.x, top}, {}, {}));
    if (arranged) {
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
    // 후보는 테마 Primary로 옅게, 포인터가 올라오면 진하게·굵게 그린다(36.2.1절).
    StyleBrush brush = StyleBrush::None();
    if (candidate) {
        brush = StyleBrush::RoundedBox(ThemeSlot::Primary, 0, ThemeSlot::Primary,
                                       over ? DropActiveOutline : DropCandidateOutline);
        brush.opacity = over ? DropActiveFillOpacity : DropCandidateFillOpacity;
    }

    if (auto set = dropHighlight_->SetStyleBrush(brush); !set) {
        Log::Warning(LogUiDemo, "The drop highlight could not be set: {Error}",
                     ErrorCodeName(set.Error()));
    }
}

bool BrowserScrollPanel::IsOsFileDragCandidate() const noexcept {
    return fileCandidate_;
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
