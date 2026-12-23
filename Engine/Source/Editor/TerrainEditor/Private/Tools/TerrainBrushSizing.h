#pragma once

namespace rocks {

// 키 한 번, 끌기 한 걸음이 붓의 값을 바꾸는 계산이다(Docs/Design/Terrain 8.9.3절 — UE
// FEdModeLandscape::ChangeBrushSize, ChangeBrushFalloff, ChangeBrushStrength). 5 %씩 바꾸고, 그것이
// 너무 작으면 정한 양만큼 바꾼다. 값만 다루고 설정은 TerrainToolDocument가 바꾼다.
//
// 사용 예:
//   values.brushRadius = TerrainBrushSizing::Radius(values.brushRadius, true, 8192.0f);
struct TerrainBrushSizing {
    // 키와 끌기로 줄일 수 있는 가장 작은 반경(cm)이다. 패널에는 더 작은 값도 넣을 수 있다.
    static constexpr float MinRadius = 10.0f;
    static constexpr float MinStrength = 0.01f;
    // 키로 바꾸는 경사로 폭(cm)의 범위다. 패널에는 더 큰 값도 넣을 수 있다.
    static constexpr float MinRampWidth = 1.0f;
    static constexpr float MaxRampWidth = 8192.0f;

    // 적어도 1 cm 바꾸고 MinRadius와 most(그보다 작으면 MinRadius) 사이로 자른다.
    static float Radius(float radius, bool increases, float most) noexcept;
    // 적어도 0.05 바꾸고 0과 1 사이로 자른다.
    static float Falloff(float falloff, bool increases) noexcept;
    // 적어도 0.05 바꾸고 MinStrength와 TerrainSculptValues::MaxStrength 사이로 자른다.
    static float Strength(float strength, bool increases) noexcept;
    // 붓 그림의 각도(도)를 10도 바꾸고 -180과 180 사이로 자른다(UE ChangeAlphaBrushRotation). 이미
    // 그 밖인 값은 안쪽으로 갈 때만 바뀐다.
    static float Rotation(float degrees, bool increases) noexcept;
    // 경사로의 폭(cm)을 적어도 1 cm 바꾸고 정수로 맞춘다(UE FLandscapeToolRamp::InputKey). 이미
    // MaxRampWidth보다 큰 값은 줄일 때만 바뀐다.
    static float RampWidth(float width, bool increases) noexcept;
};

} // namespace rocks
