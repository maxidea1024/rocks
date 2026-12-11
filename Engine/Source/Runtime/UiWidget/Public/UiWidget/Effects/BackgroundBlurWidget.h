#pragma once

#include <UiWidget/Core/ContentWidget.h>

namespace rocks::ui {

// 패널 뒤의 현재 화면을 흐리게 한 다음 자식을 선명하게 그린다.
ROCKS_CLASS()
class ROCKS_UIWIDGET_API BackgroundBlurWidget final : public ContentWidget {
    ROCKS_GENERATED_BODY()
public:
    explicit BackgroundBlurWidget(Allocator& allocator) noexcept;

    // 0이면 필터 패스를 생략한다. 단위는 대상 화면의 픽셀이다.
    Result<void> SetStrength(float pixels) noexcept;
    Result<void> SetCornerRadius(Vec4 corners) noexcept;
    // 흐림 커널 반경을 0–MaxBlurKernelSize 픽셀로 고정하고 고정을 켠다. 범위 밖은
    // InvalidArgument이고 값은 그대로다. UseAutoBlurRadius는 고정만 끄고 값을 남긴다 — 그러면
    // 강도에서 반경을 정한다 (UE bOverrideAutoRadiusCalculation과 같다).
    Result<void> SetBlurRadius(int32 kernel) noexcept;
    void UseAutoBlurRadius() noexcept;
    // 고정 반경 값이다(고정이 꺼져 있어도 남긴 값). 다시 켜려면 SetBlurRadius(BlurRadius())다.
    int32 BlurRadius() const noexcept {
        return blurRadius_;
    }

    bool IsBlurRadiusOverridden() const noexcept {
        return overrideBlurRadius_;
    }

    void SetApplyAlphaToBlur(bool apply) noexcept;
    void SetLowQuality(bool enabled) noexcept;
    Result<void> SetLowQualityFallbackBrush(const Brush& brush) noexcept;

protected:
    TypeId SlotType() const noexcept override;
    Result<SharedPtr<Element>> CreatePanel(Allocator& allocator) noexcept override;
    // 손으로 고친 애셋의 잘못된 값(음수 강도·반경, 범위 밖 고정 반경)은 Element의 이전 값으로
    // 두고 Warning을 한 번 남긴다.
    void ApplyProperties(Element& element) noexcept override;

private:
    // Element에 넘길 커널이다(고정이 꺼져 있으면 AutoBlurKernelSize).
    int32 EffectiveBlurKernel() const noexcept;

    ROCKS_PROPERTY(Name = "applyAlphaToBlur", Edit, Category = "Content")
    bool applyAlphaToBlur_ = true;
    ROCKS_PROPERTY(Name = "strength", Edit, Category = "Appearance", DisplayName = "Blur Strength",
                   Min = 0, SliderMax = 100)
    float strength_ = 0;
    ROCKS_PROPERTY(Name = "overrideBlurRadius", Edit, Category = "Appearance", Advanced,
                   InlineToggle)
    bool overrideBlurRadius_ = false;
    ROCKS_PROPERTY(Name = "blurRadius", Edit, Category = "Appearance", Advanced, Min = 0, Max = 255,
                   EnableIf = "overrideBlurRadius")
    int32 blurRadius_ = 0;
    ROCKS_PROPERTY(Name = "cornerRadius", Edit, Category = "Appearance", Advanced, Min = 0)
    Vec4 cornerRadius_{};
    ROCKS_PROPERTY(Name = "lowQuality", Edit, Category = "Appearance", Advanced,
                   Help = "Draws the fallback color instead of the blur, as on low-end devices.")
    bool lowQuality_ = false;
    ROCKS_PROPERTY(
        Name = "fallbackTint", Edit, Category = "Appearance",
        DisplayName = "Low Quality Fallback Color",
        Help = "Color drawn instead of the blur when blurring is unavailable or Low Quality is on.")
    LinearColor fallbackTint_{0, 0, 0, 0};
    ROCKS_NATIVE() Brush fallback_ {};
    // 잘못된 애셋 값을 알렸는지다(위젯마다 한 번).
    ROCKS_NATIVE() bool invalidWarned_ = false;
};

} // namespace rocks::ui
