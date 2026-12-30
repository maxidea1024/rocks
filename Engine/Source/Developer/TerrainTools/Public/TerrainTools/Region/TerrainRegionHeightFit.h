#pragma once

namespace rocks {

// 복사한 높이(0–1)를 상자의 높이에 맞추는 값이다(Docs/Design/Terrain 8.9.7절 — UE MinRelativeZ와
// RelativeScaleZ). 붙이는 높이는 (복사한 높이 − base) · scale이고 0이 상자의 바닥, 1이 천장이다.
struct TerrainRegionHeightFit {
    double base = 0.0;
    double scale = 1.0;

    friend constexpr bool operator==(const TerrainRegionHeightFit&,
                                     const TerrainRegionHeightFit&) noexcept = default;
};

} // namespace rocks
