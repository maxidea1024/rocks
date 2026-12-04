#include "RemoteTexture.h"

#include <Core/Math/MathUtility.h>
#include <UiCore/ThemeColors.h>

namespace rocks::ui {

namespace {

constexpr double LoadingIndicatorDelaySeconds = 0.150;
constexpr double LoadingDotPeriodSeconds = 1.0;
constexpr usize LoadingDotCount = 3;
constexpr float LoadingDotSpacing = 12.0f;
constexpr float LoadingDotDiameter = 6.0f;
constexpr float LoadingDotBounce = 4.0f;
constexpr double LoadingDotPhaseStep = 0.18;
constexpr float LoadingDotMinOpacity = 0.3f;
constexpr float PlaceholderIconSize = 38.0f;
constexpr float PlaceholderIconOpacity = 0.24f;
constexpr VectorImageKey PlaceholderIcon = VectorImageKey::FromPath("Common/Image");
constexpr float BrokenImageIconOpacity = 0.75f;
constexpr VectorImageKey BrokenImageIcon = VectorImageKey::FromPath("Common/BrokenImage");
// 기본 대체 바탕이다(Docs/Design/Networking/RemoteImage.ko.md 5장 — 테마 색으로 그릴 때 정한다).
constexpr float PlaceholderCornerRadius = 3.0f;
// 실패 바탕 테두리는 테마 오류 색을 이만큼 옅게 쓴다.
constexpr float FailureOutlineOpacity = 0.28f;
constexpr float FailureOutlineWidth = 1.0f;

} // namespace

RemoteImageView::RemoteImageView(Allocator& allocator) noexcept : Element(allocator) {
    SetVisibility(Visibility::SelfHitTestInvisible);
}

Brush RemoteImageView::PlaceholderBrush(const ThemeColors& theme, bool failed) const noexcept {
    if (!useDefaultPlaceholders_) {
        return failed ? failure_ : loading_;
    }

    // 기본 바탕은 그릴 때의 테마로 정한다(테마가 바뀌면 따라간다).
    if (!failed) {
        return Brush::RoundedBox(theme.Get(ThemeSlot::Header), PlaceholderCornerRadius);
    }

    LinearColor outline = theme.Get(ThemeSlot::Error);
    outline.a *= FailureOutlineOpacity;
    return Brush::RoundedBox(theme.Get(ThemeSlot::Recessed), PlaceholderCornerRadius, outline,
                             FailureOutlineWidth);
}

Result<void> RemoteImageView::SetImageSize(Vec2 size) noexcept {
    if (!size.IsFinite() || size.x < 0 || size.y < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (size_ != size) {
        size_ = size;
        InvalidateLayout();
    }

    return Result<void>::Success();
}

Result<void> RemoteImageView::SetPlaceholderBrushes(const Brush& loading,
                                                    const Brush& failure) noexcept {
    if (!loading.IsValid() || !failure.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    loading_ = loading;
    failure_ = failure;
    useDefaultPlaceholders_ = false;
    InvalidatePaint();
    return Result<void>::Success();
}

Result<void> RemoteImageView::SetFadeInDuration(double seconds) noexcept {
    if (!math::IsFinite(seconds) || seconds < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    fadeDuration_ = seconds;
    if (displayed_) {
        (void)AdvancePresentation(displayed_->presenter.Now());
    }

    return Result<void>::Success();
}

void RemoteImageView::SetPresentation(image::RemoteImageState state,
                                      const SharedPtr<detail::RemoteTexture>& request,
                                      const SharedPtr<detail::RemoteTexture>& displayed,
                                      ErrorCode error) noexcept {
    if (state == image::RemoteImageState::Loading && !displayed &&
        (state_ != image::RemoteImageState::Loading || displayed_ ||
         &request_->presenter != &request->presenter)) {
        loadingStart_ = request->presenter.Now();
    }

    const bool failureBrushChanged =
        (state_ == image::RemoteImageState::Failed) != (state == image::RemoteImageState::Failed);
    const bool brushChanged = displayed_ != displayed || failureBrushChanged;
    if (displayed_ != displayed) {
        const bool reveal = displayed && !displayed_ &&
                            state_ == image::RemoteImageState::Loading &&
                            state == image::RemoteImageState::Ready && fadeDuration_ > 0;
        imageOpacity_ = reveal ? 0.0f : 1.0f;
        if (reveal) {
            fadeStart_ = displayed->presenter.Now();
        }
    }

    state_ = state;
    error_ = error;
    request_ = request;
    displayed_ = displayed;
    if (brushChanged) {
        InvalidatePaint();
    }
}

bool RemoteImageView::AdvancePresentation(double now) noexcept {
    if (displayed_ && imageOpacity_ < 1) {
        const float opacity =
            fadeDuration_ > 0
                ? math::SmoothStep(0.0f, 1.0f,
                                   static_cast<float>((now - fadeStart_) / fadeDuration_))
                : 1.0f;
        if (opacity != imageOpacity_) {
            imageOpacity_ = opacity;
            InvalidatePaint();
        }

        return imageOpacity_ < 1;
    }

    if (useDefaultPlaceholders_ && ShouldShowLoadingIndicator()) {
        InvalidatePaint();
        return true;
    }

    return false;
}

bool RemoteImageView::ShouldShowLoadingIndicator() const noexcept {
    return state_ == image::RemoteImageState::Loading && !displayed_ &&
           request_->presenter.Now() >= loadingStart_ + LoadingIndicatorDelaySeconds;
}

image::RemoteImageState RemoteImageView::State() const noexcept {
    return state_;
}

ErrorCode RemoteImageView::Error() const noexcept {
    return error_;
}

AccessibleRole RemoteImageView::GetAccessibleRole() const noexcept {
    return AccessibleRole::Image;
}

Vec2 RemoteImageView::ComputeDesiredSize(float) const noexcept {
    return size_;
}

Result<void> RemoteImageView::PaintPlaceholder(PaintList& list, int32 layer,
                                               float opacity) const noexcept {
    const auto& geometry = GetGeometry();
    const bool failed = state_ == image::RemoteImageState::Failed;
    auto painted = list.TryAddBrush(geometry, PlaceholderBrush(list.Theme(), failed),
                                    {1, 1, 1, opacity}, layer);
    if (!painted || !useDefaultPlaceholders_) {
        return painted;
    }

    const bool animate = !failed && request_ &&
                         (state_ == image::RemoteImageState::Loading || imageOpacity_ < 1) &&
                         request_->presenter.Now() >= loadingStart_ + LoadingIndicatorDelaySeconds;
    if (!animate) {
        const float side =
            math::Min(PlaceholderIconSize, math::Min(geometry.size.x, geometry.size.y) * 0.5f);
        const Vec2 offset = (geometry.size - Vec2{side, side}) * 0.5f;
        const auto icon =
            geometry.MakeChild({side, side}, {1, 0, 0, 1, offset.x, offset.y}, {}, {});
        auto tint = list.Theme().Get(failed ? ThemeSlot::Error : ThemeSlot::Foreground);
        tint.a *= opacity * (failed ? BrokenImageIconOpacity : PlaceholderIconOpacity);
        return list.TryAddBrush(
            icon, Brush::Vector(failed ? BrokenImageIcon : PlaceholderIcon, {side, side}), tint,
            layer);
    }

    const double elapsed = request_->presenter.Now() - loadingStart_;
    const auto color = list.Theme().Get(ThemeSlot::Primary);
    // 작은 슬롯에서도 점이 넘치지 않게 그리기만 줄이고 레이아웃 크기는 유지한다.
    const float fit = math::Min(
        1.0f, math::Min(geometry.size.x / (LoadingDotSpacing * static_cast<float>(LoadingDotCount)),
                        geometry.size.y / (LoadingDotDiameter + LoadingDotBounce * 2)));
    for (usize index = 0; index < LoadingDotCount; ++index) {
        const double phase =
            math::Fmod(elapsed / LoadingDotPeriodSeconds + static_cast<double>(LoadingDotCount) -
                           static_cast<double>(index) * LoadingDotPhaseStep,
                       1.0);
        const float pulse =
            math::SmoothStep(0.0f, 1.0f, 1.0f - math::Abs(static_cast<float>(phase * 2 - 1)));
        const float diameter = LoadingDotDiameter * fit;
        const Vec2 offset{(geometry.size.x - diameter) * 0.5f +
                              (static_cast<float>(index) - 1) * LoadingDotSpacing * fit,
                          (geometry.size.y - diameter) * 0.5f - pulse * LoadingDotBounce * fit};
        const auto dot =
            geometry.MakeChild({diameter, diameter}, {1, 0, 0, 1, offset.x, offset.y}, {}, {});
        painted = list.TryAddBrush(
            dot, Brush::PillBox(color),
            {1, 1, 1, opacity * (LoadingDotMinOpacity + (1 - LoadingDotMinOpacity) * pulse)},
            layer);
        if (!painted) {
            return painted;
        }
    }

    return painted;
}

Result<void> RemoteImageView::OnPaint(PaintList& list, int32 layer) const noexcept {
    const auto& geometry = GetGeometry();
    if (!displayed_) {
        return PaintPlaceholder(list, layer, 1);
    }

    if (imageOpacity_ < 1) {
        if (auto placeholder = PaintPlaceholder(list, layer, 1 - imageOpacity_); !placeholder) {
            return placeholder;
        }
    }

    const float width = static_cast<float>(displayed_->width);
    const float height = static_cast<float>(displayed_->height);
    const float scale = math::Min(geometry.size.x / width, geometry.size.y / height);
    const Vec2 content{width * scale, height * scale};
    const Vec2 offset = (geometry.size - content) * 0.5f;
    const auto fitted = geometry.MakeChild(content, {1, 0, 0, 1, offset.x, offset.y}, {}, {});
    Brush brush;
    brush.resource = displayed_->texture;
    return list.TryAddBrush(fitted, brush, {1, 1, 1, imageOpacity_}, layer);
}

Result<void> RemoteImageView::TryAddChild(const SharedPtr<Element>&) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

} // namespace rocks::ui
