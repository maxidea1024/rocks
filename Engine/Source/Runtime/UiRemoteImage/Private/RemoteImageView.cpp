#include "RemoteTexture.h"

#include <UiCore/ThemeColors.h>

namespace rocks::ui {

using image::RemoteImageState;

namespace {
constexpr double LoadingIndicatorDelaySeconds = 0.150;
}

RemoteImageView::RemoteImageView(Allocator& allocator) noexcept : Element(allocator) {
    const auto& colors = DefaultThemeColors();
    loading_ = Brush::RoundedBox(colors.Get(ThemeSlot::Recessed), 3.0f);
    failure_ = Brush::RoundedBox(colors.Get(ThemeSlot::Recessed), 3.0f,
                                 colors.Get(ThemeSlot::Error), 1.0f);
    SetVisibility(Visibility::SelfHitTestInvisible);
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
    InvalidatePaint();
    return Result<void>::Success();
}

void RemoteImageView::SetPresentation(RemoteImageState state,
                                      const SharedPtr<detail::RemoteTexture>& request,
                                      const SharedPtr<detail::RemoteTexture>& displayed,
                                      ErrorCode error) noexcept {
    if (state == RemoteImageState::Loading && !displayed &&
        (state_ != RemoteImageState::Loading || displayed_ ||
         &request_->presenter != &request->presenter)) {
        loadingStart_ = request->presenter.Now();
    }

    const bool failureBrushChanged =
        (state_ == RemoteImageState::Failed) != (state == RemoteImageState::Failed);
    const bool brushChanged = displayed_ != displayed || failureBrushChanged;
    state_ = state;
    error_ = error;
    request_ = request;
    displayed_ = displayed;
    if (brushChanged) {
        InvalidatePaint();
    }
}

bool RemoteImageView::ShouldShowLoadingIndicator() const noexcept {
    return state_ == RemoteImageState::Loading && !displayed_ &&
           request_->presenter.Now() >= loadingStart_ + LoadingIndicatorDelaySeconds;
}

RemoteImageState RemoteImageView::State() const noexcept {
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

Result<void> RemoteImageView::OnPaint(PaintList& list, int32 layer) const noexcept {
    const auto& geometry = GetGeometry();
    if (!displayed_) {
        return list.TryAddBrush(geometry, State() == RemoteImageState::Failed ? failure_ : loading_,
                                {1, 1, 1, 1}, layer);
    }

    const float width = static_cast<float>(displayed_->width);
    const float height = static_cast<float>(displayed_->height);
    const float scale = math::Min(geometry.size.x / width, geometry.size.y / height);
    const Vec2 content{width * scale, height * scale};
    const Vec2 offset = (geometry.size - content) * 0.5f;
    const auto fitted = geometry.MakeChild(content, {1, 0, 0, 1, offset.x, offset.y}, {}, {});
    Brush brush;
    brush.resource = displayed_->texture;
    return list.TryAddBrush(fitted, brush, {1, 1, 1, 1}, layer);
}

Result<void> RemoteImageView::TryAddChild(const SharedPtr<Element>&) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

} // namespace rocks::ui
