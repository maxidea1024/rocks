#pragma once

#include <Core/Delegate.h>
#include <UiCore/ThemeColors.h>
#include <UiWidget/Core/Widget.h>

namespace rocks::ui {

// 오디오 게인이나 게임 HUD의 다이얼을 원호를 따라 조절한다. 기본 가동 범위는 왼쪽 아래에서
// 오른쪽 아래까지 시계 방향 240도다. SetValue는 모델 값을 적용하고 사용자 입력만 변경 콜백을
// 보낸다.
ROCKS_CLASS()
class ROCKS_UIWIDGET_API RadialSliderWidget final : public Widget {
    ROCKS_GENERATED_BODY()
public:
    // 이벤트 필드가 allocator를 받는다(EventReflection ED14).
    explicit RadialSliderWidget(Allocator& allocator) noexcept;
    Result<void> SetLimits(float minimum, float maximum, float step) noexcept;
    Result<void> SetValue(float value) noexcept;
    float Value() const noexcept;
    // 아래 방향이 0도다. 시작과 끝은 0~360도 안에서 지정하며 offset은 원호 전체를 회전시킨다.
    Result<void> SetArc(float startDegrees, float endDegrees, float offsetDegrees = 0) noexcept;
    void SetSnapToStep(bool enabled) noexcept;
    void SetHandVisibility(bool showHandle, bool showHand) noexcept;
    Result<void> SetColors(LinearColor track, LinearColor progress, LinearColor handle) noexcept;
    // 사건은 리플렉션 이벤트다(Docs/Design/UiToolkit 21.5a절): C++는 TryAddLambda·TryAdd(native
    // 구독), 에셋·Sparks는 TryBind(리플렉션 함수)로 받는다. 구독은 여럿일 수 있다.
    Event<float>& OnChanged() noexcept;

protected:
    Result<SharedPtr<Element>> BuildElement(ObjectRegistry& objects) noexcept override;

private:
    ROCKS_PROPERTY(ReadOnly, Name = "value", Notify, Edit, Category = "Appearance", SliderMin = 0,
                   SliderMax = 1)
    float value_ = 0;
    ROCKS_PROPERTY(ReadOnly, Name = "minimum", Edit, Category = "Appearance",
                   Help = "Value at the start of the arc.")
    float minimum_ = 0;
    ROCKS_PROPERTY(ReadOnly, Name = "maximum", Edit, Category = "Appearance",
                   Help = "Value at the end of the arc.")
    float maximum_ = 1;
    ROCKS_PROPERTY(ReadOnly, Name = "step", Edit, Category = "Appearance",
                   DisplayName = "Step Size", Min = 0, ExclusiveMin, SliderMax = 1)
    float step_ = 0.01f;
    ROCKS_PROPERTY(ReadOnly, Name = "startAngle", Edit, Category = "Appearance",
                   DisplayName = "Slider Handle Start Angle", Min = 0, Max = 360)
    float startAngle_ = 60;
    ROCKS_PROPERTY(ReadOnly, Name = "endAngle", Edit, Category = "Appearance",
                   DisplayName = "Slider Handle End Angle", Min = 0, Max = 360)
    float endAngle_ = 300;
    ROCKS_PROPERTY(ReadOnly, Name = "angularOffset", Edit, Category = "Appearance", Min = 0,
                   Max = 360)
    float angularOffset_ = 0;
    ROCKS_PROPERTY(ReadOnly, Name = "snapToStep", Edit, Category = "Appearance", Advanced,
                   DisplayName = "Mouse Uses Step")
    bool snapToStep_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "showHandle", Edit, Category = "Appearance",
                   DisplayName = "Show Slider Handle")
    bool showHandle_ = true;
    ROCKS_PROPERTY(ReadOnly, Name = "showHand", Edit, Category = "Appearance",
                   DisplayName = "Show Slider Hand")
    bool showHand_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "trackColor", Edit, Category = "Appearance",
                   DisplayName = "Slider Bar Color")
    LinearColor trackColor_ = DefaultThemeColors().Get(ThemeSlot::Input);
    ROCKS_PROPERTY(ReadOnly, Name = "progressColor", Edit, Category = "Appearance",
                   DisplayName = "Slider Progress Color")
    LinearColor progressColor_ = DefaultThemeColors().Get(ThemeSlot::Primary);
    ROCKS_PROPERTY(ReadOnly, Name = "handleColor", Edit, Category = "Appearance",
                   DisplayName = "Slider Handle Color")
    LinearColor handleColor_ = DefaultThemeColors().Get(ThemeSlot::Foreground);
    ROCKS_PROPERTY(Transient, ScriptAssignable, Name = "valueChanged", Params = "value")
    Event<float> changed_;
};

} // namespace rocks::ui
