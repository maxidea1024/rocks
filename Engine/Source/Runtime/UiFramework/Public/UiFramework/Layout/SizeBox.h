#pragma once

#include <Base/NumericLimits.h>
#include <UiCore/Element.h>

namespace rocks::ui {

// 내용 하나의 원하는 크기를 최소·최대 범위로 제한한다. 자신은 그리지 않는다.
class ROCKS_UIFRAMEWORK_API SizeBox : public Element {
    ROCKS_UI_ELEMENT(SizeBox, Element)

public:
    explicit SizeBox(Allocator& allocator) noexcept;

    Result<void> TryAddChild(const SharedPtr<Element>& child) noexcept override;

    Result<void> SetSizeRange(Vec2 minimum, Vec2 maximum) noexcept;

    // 해당 축의 원하는 크기를 고정한다. Clear 호출 시 자식 크기를 다시 사용한다.
    Result<void> SetWidthOverride(float width) noexcept;
    Result<void> SetHeightOverride(float height) noexcept;
    void ClearWidthOverride() noexcept;
    void ClearHeightOverride() noexcept;

    static bool IsValidAspectRange(float minimum, float maximum) noexcept;
    Result<void> SetAspectRatioRange(float minimum, float maximum) noexcept;

    Vec2 ComputeDesiredSize(float) const noexcept override;
    // 정한 폭과 최대 폭 안에서 내용을 잰다. 칸을 채우게 놓으면 내용은 칸의 폭을 받아 잰 것보다
    // 낮아질 수 있다. 최대 폭을 정했으면 채우지 말고 정렬해 놓는다.
    Vec2 MeasureForWidth(float width) noexcept override;
    // 부모가 폭을 모두 주면 내용도 그 폭을 받으므로, 정한 폭과 최대 폭이 아니라 그 폭에서 잰다.
    Vec2 MeasureFillingWidth(float width) noexcept override;

    Result<void> Arrange(const Geometry& geometry) noexcept override;

protected:
    // UE SBox는 흐름 방향 없이 정렬한다(SBox.cpp 196–197행 — 47.3.2절).
    FlowDirection SlotFlowDirection() const noexcept override;

private:
    Vec2 minimum_{};
    Vec2 maximum_{NumericLimits<float>::Max(), NumericLimits<float>::Max()};
    Vec2 aspectRange_{};
    Vec2 overrideSize_{};
    bool widthOverride_ = false;
    bool heightOverride_ = false;
};

} // namespace rocks::ui
