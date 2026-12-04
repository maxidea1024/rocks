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
    // 기본 사진 아이콘·로딩 점과 실패 시 깨진 사진 아이콘을 지정한 브러시로 교체한다.
    Result<void> SetPlaceholderBrushes(const Brush& loading, const Brush& failure) noexcept;
    // 첫 비동기 표시를 페이드인하는 시간(초, 기본 0.24)이다. 0은 즉시 표시한다.
    // 이미 표시 중인 이미지의 갱신과 GPU 캐시 적중에는 전환을 다시 넣지 않는다.
    Result<void> SetFadeInDuration(double seconds) noexcept;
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
    bool AdvancePresentation(double now) noexcept;
    Result<void> PaintPlaceholder(PaintList& list, int32 layer, float opacity) const noexcept;

    Vec2 size_{64, 64};
    Brush loading_;
    Brush failure_;
    SharedPtr<detail::RemoteTexture> request_;
    SharedPtr<detail::RemoteTexture> displayed_;
    double loadingStart_ = 0;
    double fadeStart_ = 0;
    double fadeDuration_ = 0.24;
    float imageOpacity_ = 1;
    bool useDefaultPlaceholders_ = true;
    image::RemoteImageState state_ = image::RemoteImageState::Empty;
    ErrorCode error_ = ErrorCode::None;
};

} // namespace rocks::ui
