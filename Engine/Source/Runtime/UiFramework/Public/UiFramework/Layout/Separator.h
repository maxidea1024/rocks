#pragma once

#include <UiCore/ColorRef.h>
#include <UiCore/Element.h>
#include <UiFramework/Layout/Orientation.h>

namespace rocks::ui {

// 구분선 기본값이다(UE SSeparator — SSeparator.cpp 22–26행: 길이 16, 두께 3, "Separator" =
// Recessed 단색 — StarshipCoreStyle.cpp 725행).
inline constexpr float SeparatorDefaultLength = 16;
inline constexpr float SeparatorDefaultThickness = 3;

// 구분선이다(Docs/Design/UiToolkit 31.3절 — UE SSeparator). 받은 영역 전체를 한 색으로 칠한다 —
// 늘어나는 칸에 두면 길이를 채운다. 원하는 크기는 (16, 두께)/(두께, 16)이다. 맞힘이 없다.
//
// 사용 예:
//   auto line = SharedPtr<Separator>::TryMake(allocator, allocator);
//   (void)line.Value()->SetThickness(1);
class ROCKS_UIFRAMEWORK_API Separator final : public Element {
    ROCKS_UI_ELEMENT(Separator, Element)

public:
    explicit Separator(Allocator& allocator,
                       Orientation orientation = Orientation::Horizontal) noexcept;

    Orientation GetOrientation() const noexcept;
    // 두께는 유한한 0 이상이어야 한다(아니면 InvalidArgument — 앞 값을 둔다).
    Result<void> SetThickness(float thickness) noexcept;
    float Thickness() const noexcept;
    void SetColor(ColorRef color) noexcept;
    ColorRef Color() const noexcept;

    Vec2 ComputeDesiredSize(float) const noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;
    AccessibleRole GetAccessibleRole() const noexcept override;

private:
    Orientation orientation_;
    float thickness_ = SeparatorDefaultThickness;
    ColorRef color_;
};

} // namespace rocks::ui
