#pragma once

namespace rocks {

// 키 한 번, 끌기 한 걸음이 원형 붓의 값을 바꾸는 계산이다(Docs/Design/Terrain 8.9.3절 — UE
// FEdModeLandscape::ChangeBrushSize, ChangeBrushFalloff, ChangeBrushStrength). 5 %씩 바꾸고, 그것이
// 너무 작으면 정한 양만큼 바꾼다. 값만 다루고 설정은 TerrainToolDocument가 바꾼다.
//
// 사용 예:
//   values.brushRadius = TerrainBrushSizing::Radius(values.brushRadius, true, 8192.0f);
struct TerrainBrushSizing {
    // 키와 끌기로 줄일 수 있는 가장 작은 반경(cm)이다. 패널에는 더 작은 값도 넣을 수 있다.
    static constexpr float MinRadius = 10.0f;
    static constexpr float MinStrength = 0.01f;

    // 적어도 1 cm 바꾸고 MinRadius와 most(그보다 작으면 MinRadius) 사이로 자른다.
    static float Radius(float radius, bool increases, float most) noexcept;
    // 적어도 0.05 바꾸고 0과 1 사이로 자른다.
    static float Falloff(float falloff, bool increases) noexcept;
    // 적어도 0.05 바꾸고 MinStrength와 TerrainSculptValues::MaxStrength 사이로 자른다.
    static float Strength(float strength, bool increases) noexcept;
};

} // namespace rocks
