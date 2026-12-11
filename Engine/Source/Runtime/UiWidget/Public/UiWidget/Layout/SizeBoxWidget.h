#pragma once

#include <UiWidget/Core/ContentWidget.h>

namespace rocks::ui {

// 자식의 최소 크기를 보장한다. 상위 레이아웃은 이 크기를 자식 측정 결과와 함께 고려한다.
ROCKS_CLASS()
class ROCKS_UIWIDGET_API SizeBoxWidget final : public ContentWidget {
    ROCKS_GENERATED_BODY()
public:
    explicit SizeBoxWidget(Allocator& allocator) noexcept;
    Result<void> SetMinimumSize(Vec2 value) noexcept;
    Result<void> SetMaximumSize(Vec2 value) noexcept;
    // 한 축의 고정 크기를 지정하고 그 축 재정의를 켠다. Clear는 재정의만 끄고 값은 남긴다(UE
    // bOverride_WidthOverride와 같다). 꺼지면 자식의 자연 크기를 다시 쓴다.
    Result<void> SetWidthOverride(float width) noexcept;
    Result<void> SetHeightOverride(float height) noexcept;
    void ClearWidthOverride() noexcept;
    void ClearHeightOverride() noexcept;
    // 최솟값과 최댓값 중 0인 쪽은 제한을 해제한다. 비율은 너비/높이다.
    Result<void> SetAspectRatioRange(float minimum, float maximum) noexcept;
    Vec2 MinimumSize() const noexcept;

protected:
    TypeId SlotType() const noexcept override;
    Result<SharedPtr<Element>> CreatePanel(Allocator& allocator) noexcept override;
    void ApplyProperties(Element& element, PropertyApplyReport& report) noexcept override;

private:
    ROCKS_PROPERTY(ReadOnly, Name = "overrideWidth", Edit, Category = "Child Layout", InlineToggle)
    bool overrideWidth_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "widthOverride", Edit, Category = "Child Layout", Min = 0,
                   EnableIf = "overrideWidth")
    float widthOverride_ = 0;
    ROCKS_PROPERTY(ReadOnly, Name = "overrideHeight", Edit, Category = "Child Layout", InlineToggle)
    bool overrideHeight_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "heightOverride", Edit, Category = "Child Layout", Min = 0,
                   EnableIf = "overrideHeight")
    float heightOverride_ = 0;
    ROCKS_PROPERTY(Name = "minimumSize", Edit, Category = "Child Layout",
                   DisplayName = "Min Desired Size", Min = 0)
    Vec2 minimumSize_{};
    ROCKS_PROPERTY(ReadOnly, Name = "maximumSize", Edit, Category = "Child Layout",
                   DisplayName = "Max Desired Size", Min = 0)
    Vec2 maximumSize_{NumericLimits<float>::Max(), NumericLimits<float>::Max()};
    ROCKS_PROPERTY(
        ReadOnly, Name = "aspectRange", Edit, Category = "Child Layout",
        DisplayName = "Aspect Ratio Range", Min = 0,
        Help = "Width divided by height. X is the minimum, Y the maximum; 0 removes that limit.")
    Vec2 aspectRange_{};
};

} // namespace rocks::ui
