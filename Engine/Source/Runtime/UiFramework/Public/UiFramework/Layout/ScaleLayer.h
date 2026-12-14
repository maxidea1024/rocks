#pragma once

#include <UiCore/Element.h>

namespace rocks::ui {

// 자식의 측정 배율과 배치 변환에 같은 상대 배율을 적용한다.
class ROCKS_UIFRAMEWORK_API ScaleLayer : public Element {
    ROCKS_UI_ELEMENT(ScaleLayer, Element)

public:
    explicit ScaleLayer(Allocator& allocator) noexcept;

    Result<void> TryAddChild(const SharedPtr<Element>& child) noexcept override;
    Result<void> SetScale(float scale) noexcept;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;

protected:
    // UE SDPIScaler는 흐름 방향을 읽지 않는다(47.3.2절).
    FlowDirection SlotFlowDirection() const noexcept override;
    float RelativeLayoutScale() const noexcept override;

private:
    float scale_ = 1;
};

} // namespace rocks::ui
