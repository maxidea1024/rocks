#pragma once

#include <RemoteImage/RemoteImageService.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class RemoteImagePresenter;

namespace detail {
struct RemoteTexture;
}

// 고정된 레이아웃 안에 URL 이미지나 대체 브러시를 표시한다. 성공한 이미지는
// 종횡비를 유지해 가운데 맞춘다. 로드와 GPU 업로드는 UI 스레드의 presenter가 관리한다.
class ROCKS_UIREMOTEIMAGE_API RemoteImageView final : public Element {
    ROCKS_UI_ELEMENT(RemoteImageView, Element)

public:
    explicit RemoteImageView(Allocator& allocator) noexcept;

    Result<void> SetImageSize(Vec2 size) noexcept;
    Result<void> SetPlaceholderBrushes(const Brush& loading, const Brush& failure) noexcept;
    image::RemoteImageState State() const noexcept;
    ErrorCode Error() const noexcept;
    // 표시 중인 이미지 없이 150ms 이상 기다렸을 때 호스트의 로딩 안내를 표시한다.
    bool ShouldShowLoadingIndicator() const noexcept;

    AccessibleRole GetAccessibleRole() const noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;
    Result<void> TryAddChild(const SharedPtr<Element>& child) noexcept override;

private:
    friend class RemoteImagePresenter;
    void SetPresentation(image::RemoteImageState state,
                         const SharedPtr<detail::RemoteTexture>& request,
                         const SharedPtr<detail::RemoteTexture>& displayed,
                         ErrorCode error = ErrorCode::None) noexcept;

    Vec2 size_{64, 64};
    Brush loading_;
    Brush failure_;
    SharedPtr<detail::RemoteTexture> request_;
    SharedPtr<detail::RemoteTexture> displayed_;
    double loadingStart_ = 0;
    image::RemoteImageState state_ = image::RemoteImageState::Empty;
    ErrorCode error_ = ErrorCode::None;
};

} // namespace rocks::ui
