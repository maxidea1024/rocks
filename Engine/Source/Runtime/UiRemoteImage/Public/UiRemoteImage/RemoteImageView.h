#pragma once

#include <RemoteImage/RemoteImageService.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class RemoteImagePresenter;
class ThemeColors;

namespace detail {

struct RemoteTexture;
}

// 원격 이미지 칸의 기본 크기와 첫 표시 페이드인 시간이다(RemoteImage.ko.md 5장).
inline constexpr Vec2 RemoteImageDefaultSize{64.0f, 64.0f};
inline constexpr double RemoteImageFadeInSeconds = 0.24;

// 원격 이미지 칸이다(Docs/Design/Networking/RemoteImage.ko.md 5장). 고정된 크기 안에 URL 이미지나
// 대체 바탕을 그린다. 성공한 이미지는 종횡비를 유지해 가운데 맞춘다. 내려받기·해독·GPU 업로드는 UI
// 스레드의 RemoteImagePresenter가 맡고 이 요소는 그 결과를 그리기만 한다(SetUrl은 presenter에
// 있다). 기본 대체 바탕·아이콘은 그릴 때의 테마 색이다.
//
// 수명: 이 요소가 쥔 텍스처는 presenter를 참조하므로 presenter보다 먼저 부서지거나 presenter가
// 부서질 때 비워진다(presenter 소멸자가 자기 텍스처를 쥔 모든 뷰를 비운다).
//
// 사용 예:
//   auto view = SharedPtr<RemoteImageView>::TryMake(allocator, allocator);
//   (void)view.Value()->SetImageSize({128, 96});
//   (void)presenter.SetUrl(view.Value(), "https://example.com/a.png");
class ROCKS_UIREMOTEIMAGE_API RemoteImageView final : public Element {
    ROCKS_UI_ELEMENT(RemoteImageView, Element)

public:
    explicit RemoteImageView(Allocator& allocator) noexcept;

    // 칸 크기다(원하는 크기 — 이미지는 이 안에 종횡비를 지켜 맞춘다). 음수·비유한이면
    // InvalidArgument이고 그대로다.
    Result<void> SetImageSize(Vec2 size) noexcept;
    // 기본 사진 아이콘·로딩 점과 실패 시 깨진 사진 아이콘을 지정한 브러시로 교체한다(테마를
    // 따르지 않는 고정 바탕). 무효 brush면 InvalidArgument다.
    Result<void> SetPlaceholderBrushes(const Brush& loading, const Brush& failure) noexcept;
    // 첫 비동기 표시를 페이드인하는 시간(초, 기본 RemoteImageFadeInSeconds)이다. 0은 즉시 표시한다.
    // 이미 표시 중인 이미지의 갱신과 GPU 캐시 적중에는 전환을 다시 넣지 않는다. 음수·비유한이면
    // InvalidArgument다.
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
    // 대체 바탕이다(기본이면 theme 색으로, 바꿨으면 그 brush).
    Brush PlaceholderBrush(const ThemeColors& theme, bool failed) const noexcept;

    Vec2 size_ = RemoteImageDefaultSize;
    Brush loading_;
    Brush failure_;
    SharedPtr<detail::RemoteTexture> request_;
    SharedPtr<detail::RemoteTexture> displayed_;
    double loadingStart_ = 0;
    double fadeStart_ = 0;
    double fadeDuration_ = RemoteImageFadeInSeconds;
    float imageOpacity_ = 1;
    bool useDefaultPlaceholders_ = true;
    image::RemoteImageState state_ = image::RemoteImageState::Empty;
    ErrorCode error_ = ErrorCode::None;
};

} // namespace rocks::ui
