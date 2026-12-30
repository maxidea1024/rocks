#pragma once

#include <Core/Delegate.h>
#include <UiWidget/Core/Widget.h>
#include <UiWidget/Numeric/WidgetSpinCommitReason.h>

namespace rocks::ui {

class NumericEntryBox;

// 숫자 입력 칸이다(에디터 SNumericEntryBox 대응 — UMG에 없음, Docs/Design/UiToolkit 24.8절). 값이
// 없으면(hasValue 끔) 미정 글자를 보이고, allowSpin이면 값이 있을 때 스핀(끌기)이다. label이 빈
// 글자가 아니면 칸 왼쪽에 글자 레이블을 둔다. 화면을 구성하기 전에 WidgetTree에 텍스트 셰이퍼를
// 지정한다.
ROCKS_CLASS()
class ROCKS_UIWIDGET_API NumericEntryBoxWidget final : public Widget {
    ROCKS_GENERATED_BODY()
public:
    // 이벤트 필드가 allocator를 받는다(EventReflection ED14).
    explicit NumericEntryBoxWidget(Allocator& allocator) noexcept;

    // 값이다(빈 값이면 미정). 비유한이면 InvalidArgument다.
    Result<void> SetValue(Optional<float> value) noexcept;
    Optional<float> Value() const noexcept;
    // 값 범위·슬라이더 범위다(SpinBoxWidget과 같은 규칙).
    Result<void> SetValueRange(Optional<float> minimum, Optional<float> maximum) noexcept;
    Result<void> SetSliderRange(Optional<float> minimum, Optional<float> maximum) noexcept;
    Result<void> SetDelta(float delta) noexcept;
    Result<void> SetFractionalDigits(int32 minimum, int32 maximum) noexcept;
    // 미정 값 글자다(기본 "---" — 창 언어를 따른다). 무효 Text는 InvalidArgument다.
    Result<void> SetUndeterminedText(const Text& text) noexcept;
    // 바깥 글자 레이블이다(빈 Text면 없음 — 창 언어를 따른다). 만든 뒤에 바꾸면 다음 구성 때
    // 보인다.
    Result<void> SetLabel(const Text& label) noexcept;
    // 단위 기호다("cm"·"deg" — 빈 글자면 없음). 모르는 기호면 InvalidArgument다.
    Result<void> SetUnits(StringView unit, StringView displayUnit, bool bestFit) noexcept;

    Event<float>& OnChanged() noexcept;
    Event<float, WidgetSpinCommitReason>& OnCommitted() noexcept;
    Event<>& OnDragBegin() noexcept;
    Event<float>& OnDragEnd() noexcept;
    // 미정 값에 친 글자다. 구독이 있으면 글자를 그대로 받고, 없으면 칸이 읽어 값으로 확정한다(UE
    // OnUndeterminedValueCommitted).
    Event<const String&, WidgetSpinCommitReason>& OnUndeterminedCommitted() noexcept;

protected:
    Result<SharedPtr<Element>> BuildElement(ObjectRegistry& objects) noexcept override;

private:
    Result<void> ApplyRanges(NumericEntryBox& entry) const noexcept;

    ROCKS_PROPERTY(ReadOnly, Name = "hasValue", Edit, Category = "Content",
                   Help = "When off, the box shows Undetermined Text instead of the value.")
    bool hasValue_ = true;
    ROCKS_PROPERTY(ReadOnly, Name = "value", Notify, Edit, Category = "Content") float value_ = 0;
    ROCKS_PROPERTY(ReadOnly, Name = "allowSpin", Edit, Category = "Slider") bool allowSpin_ = false;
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
    ROCKS_PROPERTY(ReadOnly, Name = "minFractionalDigits", Edit, Category = "Slider", Min = 0,
                   Max = 15)
    int32 minFractionalDigits_ = 1;
    ROCKS_PROPERTY(ReadOnly, Name = "maxFractionalDigits", Edit, Category = "Slider", Min = 0,
                   Max = 15)
    int32 maxFractionalDigits_ = 6;
    ROCKS_PROPERTY(ReadOnly, Name = "undeterminedText", Edit, Category = "Content")
    Text undeterminedText_;
    ROCKS_PROPERTY(ReadOnly, Name = "label", Edit, Category = "Content") Text label_;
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
    ROCKS_PROPERTY(Transient, ScriptAssignable, Name = "valueChanged", Params = "value")
    Event<float> changed_;
    ROCKS_PROPERTY(Transient, ScriptAssignable, Name = "valueCommitted", Params = "value,reason")
    Event<float, WidgetSpinCommitReason> committed_;
    ROCKS_PROPERTY(Transient, ScriptAssignable, Name = "beginSliderMovement") Event<> beginDrag_;
    ROCKS_PROPERTY(Transient, ScriptAssignable, Name = "endSliderMovement", Params = "value")
    Event<float> endDrag_;
    ROCKS_PROPERTY(Transient, ScriptAssignable, Name = "undeterminedCommitted",
                   Params = "text,reason")
    Event<const String&, WidgetSpinCommitReason> undeterminedCommitted_;
};

} // namespace rocks::ui
