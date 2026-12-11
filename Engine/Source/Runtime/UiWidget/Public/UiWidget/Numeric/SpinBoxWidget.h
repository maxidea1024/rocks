#pragma once

#include <Core/Delegate.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiWidget/Core/Widget.h>
#include <UiWidget/Numeric/WidgetSpinCommitReason.h>

namespace rocks::ui {

// 끌기·방향키·휠·글자(수식)로 숫자를 조절한다(UMG USpinBox 대응 — Docs/Design/UiToolkit 24.8절).
// 값과 범위·슬라이더 범위·Delta·자릿수·지수·단위는 위젯 트리에 저장된다. 범위는 UMG bOverride_*처럼
// 켬 표지와 값 쌍이다. 화면을 구성하기 전에 WidgetTree에 텍스트 셰이퍼를 지정한다.
ROCKS_CLASS()
class ROCKS_UIWIDGET_API SpinBoxWidget final : public Widget {
    ROCKS_GENERATED_BODY()
public:
    // 이벤트 필드가 allocator를 받는다(EventReflection ED14).
    explicit SpinBoxWidget(Allocator& allocator) noexcept;

    // 값이다. 값 범위로 자른다. 비유한이면 InvalidArgument다.
    Result<void> SetValue(float value) noexcept;
    float Value() const noexcept;
    // 값 범위다(빈 값이면 그쪽 범위 없음 — UMG bOverride_MinValue 끔). 최소 > 최대·비유한이면
    // InvalidArgument다.
    Result<void> SetValueRange(Optional<float> minimum, Optional<float> maximum) noexcept;
    // 슬라이더(끌기 채움) 범위다. 정하지 않으면 값 범위를 따른다(UE).
    Result<void> SetSliderRange(Optional<float> minimum, Optional<float> maximum) noexcept;
    // 끌기·키 한 단계 값이다(0이면 연속 — UE Delta). 음수·비유한이면 InvalidArgument다.
    Result<void> SetDelta(float delta) noexcept;
    void SetAlwaysUsesDeltaSnap(bool enabled) noexcept;
    Result<void> SetFractionalDigits(int32 minimum, int32 maximum) noexcept;
    void SetSliderEnabled(bool enabled) noexcept;
    // 슬라이더 지수다(1이면 선형). 0 이하·비유한이면 InvalidArgument다.
    Result<void> SetSliderExponent(float exponent) noexcept;
    Result<void> SetMinDesiredWidth(float width) noexcept;
    void SetWheelEnabled(bool enabled) noexcept;
    void SetClearKeyboardFocusOnCommit(bool enabled) noexcept;
    void SetSelectAllTextOnCommit(bool enabled) noexcept;
    // 단위 기호다("cm"·"deg" — 빈 글자면 없음). 모르는 기호면 InvalidArgument다.
    Result<void> SetUnits(StringView unit, StringView displayUnit, bool bestFit) noexcept;

    // 사건은 리플렉션 이벤트다(Docs/Design/UiToolkit 21.5a절): C++는 TryAddLambda·TryAdd(native
    // 구독), 에셋·Sparks는 TryBind(리플렉션 함수)로 받는다. 구독은 여럿일 수 있다.
    Event<float>& OnChanged() noexcept;
    Event<float, WidgetSpinCommitReason>& OnCommitted() noexcept;
    Event<>& OnDragBegin() noexcept;
    Event<float>& OnDragEnd() noexcept;

protected:
    Result<SharedPtr<Element>> BuildElement(ObjectRegistry& objects) noexcept override;

private:
    Result<void> ApplyRanges(SpinBox& box) const noexcept;

    ROCKS_PROPERTY(ReadOnly, Name = "value", Notify, Edit, Category = "Content") float value_ = 0;
    ROCKS_PROPERTY(ReadOnly, Name = "hasMinValue", Edit, Category = "Content", InlineToggle)
    bool hasMinValue_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "minValue", Edit, Category = "Content",
                   DisplayName = "Minimum Value", EnableIf = "hasMinValue")
    float minValue_ = 0;
    ROCKS_PROPERTY(ReadOnly, Name = "hasMaxValue", Edit, Category = "Content", InlineToggle)
    bool hasMaxValue_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "maxValue", Edit, Category = "Content",
                   DisplayName = "Maximum Value", EnableIf = "hasMaxValue")
    float maxValue_ = 0;
    ROCKS_PROPERTY(ReadOnly, Name = "hasMinSliderValue", Edit, Category = "Content", InlineToggle)
    bool hasMinSliderValue_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "minSliderValue", Edit, Category = "Content",
                   DisplayName = "Minimum Slider Value", EnableIf = "hasMinSliderValue")
    float minSliderValue_ = 0;
    ROCKS_PROPERTY(ReadOnly, Name = "hasMaxSliderValue", Edit, Category = "Content", InlineToggle)
    bool hasMaxSliderValue_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "maxSliderValue", Edit, Category = "Content",
                   DisplayName = "Maximum Slider Value", EnableIf = "hasMaxSliderValue")
    float maxSliderValue_ = 0;
    ROCKS_PROPERTY(ReadOnly, Name = "delta", Edit, Category = "Slider", Min = 0) float delta_ = 0;
    ROCKS_PROPERTY(ReadOnly, Name = "alwaysUsesDeltaSnap", Edit, Category = "Slider")
    bool alwaysUsesDeltaSnap_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "sliderEnabled", Edit, Category = "Slider",
                   DisplayName = "Enable Slider")
    bool sliderEnabled_ = true;
    ROCKS_PROPERTY(ReadOnly, Name = "sliderExponent", Edit, Category = "Slider", Min = 0,
                   ExclusiveMin)
    float sliderExponent_ = 1;
    ROCKS_PROPERTY(ReadOnly, Name = "minFractionalDigits", Edit, Category = "Slider", Min = 0,
                   Max = 15)
    int32 minFractionalDigits_ = 1;
    ROCKS_PROPERTY(ReadOnly, Name = "maxFractionalDigits", Edit, Category = "Slider", Min = 0,
                   Max = 15)
    int32 maxFractionalDigits_ = 6;
    ROCKS_PROPERTY(ReadOnly, Name = "minDesiredWidth", Edit, Category = "Display", Advanced,
                   DisplayName = "Minimum Desired Width", Min = 0)
    float minDesiredWidth_ = 0;
    ROCKS_PROPERTY(ReadOnly, Name = "wheelEnabled", Edit, Category = "Input",
                   Help = "Lets the mouse wheel change the value.")
    bool wheelEnabled_ = true;
    ROCKS_PROPERTY(ReadOnly, Name = "clearKeyboardFocusOnCommit", Edit, Category = "Input",
                   Advanced)
    bool clearKeyboardFocusOnCommit_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "selectAllTextOnCommit", Edit, Category = "Input", Advanced)
    bool selectAllTextOnCommit_ = true;
    ROCKS_PROPERTY(ReadOnly, Name = "unit", Edit, Category = "Display", Advanced,
                   Help = "Unit the value is stored in, such as cm or Seconds; empty for none.")
    String unit_;
    ROCKS_PROPERTY(ReadOnly, Name = "displayUnit", Edit, Category = "Display", Advanced,
                   Help = "Unit shown in the box; empty shows Unit.")
    String displayUnit_;
    ROCKS_PROPERTY(
        ReadOnly, Name = "bestFitUnit", Edit, Category = "Display", Advanced,
        Help = "Shows the value in the unit that reads best, such as km for a large cm value.")
    bool bestFitUnit_ = false;
    ROCKS_PROPERTY(Transient, ScriptAssignable, Name = "valueCommitted", Params = "value,reason")
    Event<float, WidgetSpinCommitReason> committed_;
    ROCKS_PROPERTY(Transient, ScriptAssignable, Name = "beginSliderMovement") Event<> beginDrag_;
    ROCKS_PROPERTY(Transient, ScriptAssignable, Name = "endSliderMovement", Params = "value")
    Event<float> endDrag_;
    ROCKS_PROPERTY(Transient, ScriptAssignable, Name = "valueChanged", Params = "value")
    Event<float> changed_;
};

} // namespace rocks::ui
