#pragma once

#include <UiCore/Element.h>

// 선 견본이다(Docs/Design/UiToolkit 30.5절 — Effects 탭): 두께 1·3·8(안티에일리어싱 끔·켬),
// 점선, 날카로운 꺾임(나눔)과 완만한 꺾임(마이터), 삼각형 채움.
namespace rocks::ui::gallery {

// 견본 크기다.
inline constexpr Vec2 LineSampleSize{320, 90};

class LineSample final : public Element {
    ROCKS_UI_ELEMENT(LineSample, Element)

public:
    explicit LineSample(Allocator& allocator) noexcept;

    Vec2 ComputeDesiredSize(float) const noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;
};

} // namespace rocks::ui::gallery
