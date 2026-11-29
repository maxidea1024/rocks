#pragma once

#include <UiFramework/Colors/ColorArea.h>

namespace rocks::ui {

// 스펙트럼 원하는 크기다(UE ColorSpectrum.Spectrum 256×256).
inline constexpr Vec2 ColorSpectrumSize{256.0f, 256.0f};

// 색 스펙트럼이다(Docs/Design/UiToolkit 25.4절 — UE SColorSpectrum). 가로 = 색상, 위 = 흰색,
// 가운데 = 순색, 아래 = 검정이다(n.y > 0.5면 S = 1·V = 2(1 − n.y), 아니면 S = 2·n.y·V = 1). S <
// 1이면서 V < 1인 색은 스펙트럼에 없어 선택자를 그리지 않는다. 키: 왼쪽·오른쪽 = 색상 ∓·±1°,
// 위·아래 = 세로 축 ∓·±0.01.
class ROCKS_UIFRAMEWORK_API ColorSpectrum final : public ColorArea {
    ROCKS_UI_ELEMENT(ColorSpectrum, ColorArea)

public:
    explicit ColorSpectrum(Allocator& allocator) noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;

protected:
    Optional<uint32> RegionAt(Vec2 local) const noexcept override;
    LinearColor ColorAt(uint32 region, Vec2 point) const noexcept override;
    Vec2 ClampToRegion(uint32 region, Vec2 point) const noexcept override;
    Optional<Vec2> SelectorPoint(uint32 region) const noexcept override;
    float DragScale(uint32 region) const noexcept override;
    Optional<LinearColor> StepByKey(input::Key key, float scale) const noexcept override;
    Result<void> PaintArea(PaintList& list, int32 layer) const noexcept override;
};

} // namespace rocks::ui
