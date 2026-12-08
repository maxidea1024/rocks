#pragma once

#include <ToolElements/Colors/ColorArea.h>

namespace rocks::ui {

// 사각형·색상 막대 크기다(25.4절 — 200×200 사각형 + 간격 + 28×200 막대). 간격은 선택기 열 간격
// 테마 칸이다(`ColorPickerStyle::columnGap` 기본 20 — 42.7절 UWS4a).
inline constexpr float ColorSquareSide = 200.0f;
inline constexpr float ColorSquareBarWidth = 28.0f;

// 채도·명도 사각형과 세로 색상 막대다(Docs/Design/UiToolkit 25.4절 — Rocks 추가, 포토샵식). 사각형
// 가로 = 채도, 위 = 명도 1 → 아래 = 0, 막대 위 = 0° → 아래 = 359.999°. 구역 0은 사각형, 1은 막대다.
// 키: 왼쪽·오른쪽 = 채도 ∓·±0.01, 위·아래 = 명도 ±·∓0.01, PageUp·PageDown = 색상 ∓·±1°.
class ROCKS_TOOLELEMENTS_API ColorSquare final : public ColorArea {
    ROCKS_UI_ELEMENT(ColorSquare, ColorArea)

public:
    explicit ColorSquare(Allocator& allocator) noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;

protected:
    Optional<uint32> RegionAt(Vec2 local) const noexcept override;
    LinearColor ColorAt(uint32 region, Vec2 point) const noexcept override;
    Vec2 ClampToRegion(uint32 region, Vec2 point) const noexcept override;
    Optional<Vec2> SelectorPoint(uint32 region) const noexcept override;
    Optional<LinearColor> StepByKey(input::Key key, float scale) const noexcept override;
    Result<void> PaintArea(PaintList& list, int32 layer) const noexcept override;

public:
    // 사각형·막대 사각형(로컬)이다(시험·선택기).
    Box2<float> SquareBounds() const noexcept;
    Box2<float> BarBounds() const noexcept;

protected:
    uint32 RegionCount() const noexcept override;
};

} // namespace rocks::ui
