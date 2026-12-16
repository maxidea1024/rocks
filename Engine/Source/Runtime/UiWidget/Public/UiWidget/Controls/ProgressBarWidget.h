#pragma once

#include <UiWidget/Core/Widget.h>
#include <UiFramework/Controls/ProgressBar.h>
#include <UiWidget/Controls/WidgetProgressDirection.h>
#include <UiWidget/Controls/WidgetProgressBarStyle.h>
#include <UiWidget/Controls/WidgetProgressFillStyle.h>
#include <Core/Optional.h>

namespace rocks::ui {

// 0~1 범위의 진행률을 표시한다. SetValue로 설정한 값은 화면을 재구성해도 유지된다.
ROCKS_CLASS()
class ROCKS_UIWIDGET_API ProgressBarWidget final : public Widget {
    ROCKS_GENERATED_BODY()

public:
    Result<void> SetValue(float value) noexcept;
    // 채움 방향과 불확정 상태를 저장해 네이티브 위젯을 다시 만들어도 복원한다.
    Result<void> SetDirection(ProgressDirection direction) noexcept;
    ProgressDirection Direction() const noexcept;
    Result<void> SetFillBrush(const Brush& brush) noexcept;
    Result<void> SetFillColor(LinearColor color) noexcept;
    // 저장된 채움 색이다(SetFillColor 값 — 기본 흰색).
    LinearColor FillColor() const noexcept;
    Result<void> SetFillStyle(ProgressFillStyle style) noexcept;
    // 저장하는 모양이다(UE UProgressBar::WidgetStyle — Docs/Design/UiToolkit 51.5절 "Widget 스타일
    // 저장"). 정하지 않으면 활성 앱 스타일의 "ProgressBar"다. 값이 바꿀 수 없는 brush를 담으면
    // InvalidArgument이고 아무것도 바꾸지 않는다. 실행 중 비우기는 없다(편집기가 비우면 Widget을
    // 다시 만든다). SetFillBrush로 덮은 채움은 이 모양의 채움보다 앞선다.
    // 예: 흰 채움 + SetFillColor(빨강) = 빨강 막대(UE FillImage tint 흰색 + FillColorAndOpacity).
    Result<void> SetWidgetStyle(const WidgetProgressBarStyle& style) noexcept;
    const Optional<WidgetProgressBarStyle>& GetWidgetStyle() const noexcept;
    Result<void> SetBorderPadding(Vec2 padding) noexcept;
    void SetMarquee(bool enabled) noexcept;
    bool IsMarquee() const noexcept;
    float Value() const noexcept;
    void ReleaseElements() noexcept override;

protected:
    Result<SharedPtr<Element>> BuildElement(ObjectRegistry& objects) noexcept override;
    void ApplyProperties(Element& element, PropertyApplyReport& report) noexcept override;

private:
    ROCKS_PROPERTY(ReadOnly, Name = "value", Notify, Edit, Category = "Progress",
                   DisplayName = "Percent", Min = 0, Max = 1)
    float value_ = 0;
    ROCKS_PROPERTY(ReadOnly, Name = "direction", Edit, Category = "Progress",
                   DisplayName = "Bar Fill Type")
    WidgetProgressDirection direction_ = WidgetProgressDirection::LeftToRight;
    ROCKS_PROPERTY(ReadOnly, Name = "marquee", Notify, Edit, Category = "Progress",
                   DisplayName = "Is Marquee")
    bool marquee_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "fillColor", Notify, Edit, Category = "Appearance",
                   DisplayName = "Fill Color And Opacity")
    LinearColor fillColor_{1, 1, 1, 1};
    ROCKS_PROPERTY(ReadOnly, Name = "borderPadding", Edit, Category = "Progress", Min = 0)
    Vec2 borderPadding_{};
    ROCKS_PROPERTY(ReadOnly, Name = "fillStyle", Edit, Category = "Progress",
                   DisplayName = "Bar Fill Style")
    WidgetProgressFillStyle fillStyle_ = WidgetProgressFillStyle::Scale;
    ROCKS_PROPERTY(ReadOnly, Name = "widgetStyle", Edit, Category = "Style", DisplayName = "Style")
    Optional<WidgetProgressBarStyle> widgetStyle_;
    ROCKS_NATIVE() Brush fillBrush_ {};
    // SetFillBrush를 불렀는지다. 부르지 않았으면 Element가 스타일 채움(UE "ProgressBar")을 쓴다.
    ROCKS_NATIVE() bool customFill_ = false;
    ROCKS_NATIVE() SharedPtr<ProgressBar> bar_;
};

} // namespace rocks::ui
