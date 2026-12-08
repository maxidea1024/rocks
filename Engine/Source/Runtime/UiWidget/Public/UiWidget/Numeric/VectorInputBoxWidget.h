#pragma once

#include <Core/Delegate.h>
#include <UiWidget/Core/Widget.h>
#include <UiWidget/Numeric/WidgetSpinCommitReason.h>

namespace rocks::ui {

// 벡터 입력이다(에디터 SNumericVectorInputBox 대응 — Docs/Design/UiToolkit 24.8절). 성분 2–4개마다
// 숫자 입력 칸을 가로로 둔다. hasX…hasW를 끄면 그 성분은 미정("Multiple Values")이다. 사건은 성분
// 번호(0 = X)를 싣는다. swizzle·비율 고정·토글은 Element(VectorInputBox) 설정이다. 화면을 구성하기
// 전에 WidgetTree에 텍스트 셰이퍼를 지정한다.
ROCKS_CLASS()
class ROCKS_UIWIDGET_API VectorInputBoxWidget final : public Widget {
    ROCKS_GENERATED_BODY()
public:
    // 이벤트 필드가 allocator를 받는다(EventReflection ED14).
    explicit VectorInputBoxWidget(Allocator& allocator) noexcept;

    // 성분 수(2–4)다. 밖이면 InvalidArgument다. 다음 구성부터 보인다.
    Result<void> SetComponentCount(uint32 count) noexcept;
    uint32 ComponentCount() const noexcept;
    // 성분 값이다(빈 값이면 미정). 범위 밖 성분·비유한이면 InvalidArgument다.
    Result<void> SetComponent(uint32 component, Optional<float> value) noexcept;
    Optional<float> Component(uint32 component) const noexcept;
    void SetAllowSpin(bool enabled) noexcept;
    void SetColorAxisLabels(bool enabled) noexcept;
    Result<void> SetSpinDelta(float delta) noexcept;
    Result<void> SetFractionalDigits(int32 minimum, int32 maximum) noexcept;
    // 단위 기호다("cm"·"deg" — 빈 글자면 없음). 모르는 기호면 InvalidArgument다.
    Result<void> SetUnits(StringView unit, StringView displayUnit, bool bestFit) noexcept;

    Event<int32, float>& OnComponentChanged() noexcept;
    Event<int32, float, WidgetSpinCommitReason>& OnComponentCommitted() noexcept;
    Event<int32>& OnDragBegin() noexcept;
    Event<int32, float>& OnDragEnd() noexcept;

protected:
    Result<SharedPtr<Element>> BuildElement(ObjectRegistry& objects) noexcept override;

private:
    float* ComponentField(uint32 component) noexcept;
    bool* ComponentFlag(uint32 component) noexcept;
    void StoreComponent(uint32 component, float value) noexcept;
    // 성분 필드(x·y·z·w — Notify)의 바뀜을 알린다.
    void NotifyComponent(uint32 component) noexcept;

    ROCKS_PROPERTY(ReadOnly, Name = "componentCount") int32 componentCount_ = 3;
    ROCKS_PROPERTY(ReadOnly, Name = "x", Notify) float x_ = 0;
    ROCKS_PROPERTY(ReadOnly, Name = "y", Notify) float y_ = 0;
    ROCKS_PROPERTY(ReadOnly, Name = "z", Notify) float z_ = 0;
    ROCKS_PROPERTY(ReadOnly, Name = "w", Notify) float w_ = 0;
    ROCKS_PROPERTY(ReadOnly, Name = "hasX") bool hasX_ = true;
    ROCKS_PROPERTY(ReadOnly, Name = "hasY") bool hasY_ = true;
    ROCKS_PROPERTY(ReadOnly, Name = "hasZ") bool hasZ_ = true;
    ROCKS_PROPERTY(ReadOnly, Name = "hasW") bool hasW_ = true;
    ROCKS_PROPERTY(ReadOnly, Name = "allowSpin") bool allowSpin_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "colorAxisLabels") bool colorAxisLabels_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "spinDelta") float spinDelta_ = 1;
    ROCKS_PROPERTY(ReadOnly, Name = "minFractionalDigits") int32 minFractionalDigits_ = 1;
    ROCKS_PROPERTY(ReadOnly, Name = "maxFractionalDigits") int32 maxFractionalDigits_ = 6;
    ROCKS_PROPERTY(ReadOnly, Name = "unit") String unit_;
    ROCKS_PROPERTY(ReadOnly, Name = "displayUnit") String displayUnit_;
    ROCKS_PROPERTY(ReadOnly, Name = "bestFitUnit") bool bestFitUnit_ = false;
    ROCKS_PROPERTY(Transient, ScriptAssignable, Name = "componentChanged",
                   Params = "component,value")
    Event<int32, float> changed_;
    ROCKS_PROPERTY(Transient, ScriptAssignable, Name = "componentCommitted",
                   Params = "component,value,reason")
    Event<int32, float, WidgetSpinCommitReason> committed_;
    ROCKS_PROPERTY(Transient, ScriptAssignable, Name = "beginSliderMovement", Params = "component")
    Event<int32> beginDrag_;
    ROCKS_PROPERTY(Transient, ScriptAssignable, Name = "endSliderMovement",
                   Params = "component,value")
    Event<int32, float> endDrag_;
};

} // namespace rocks::ui
