#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <TerrainTools/Sculpt/TerrainNoiseMode.h>

namespace rocks {

// 칠 layer weight 하나를 고치는 식이다(Docs/Design/Terrain 8.10.2절). 높이와 같은 식(Smooth,
// Flatten)은 TerrainSculpt가 갖는다. 할당하지 않고 상태가 없다.
//
// 사용 예:
//   const float strength = TerrainPaint::Strength(0.3f, 2.2f);
//   const int32 amount = TerrainPaint::Amount(brushValue, strength);
//   weight = TerrainPaint::Raise(weight, weight, amount);
class ROCKS_TERRAINTOOLS_API TerrainPaint final {
public:
    static constexpr int32 MaxWeight = 255;

    // 도구 세기에 프로젝트 설정의 지수를 준 값이다. 세기가 0 이하면 0이다.
    static float Strength(float toolStrength, float gamma) noexcept;

    // 붓 값 하나가 옮기는 양이다. 세기가 0보다 크면 붓 값 1에서 적어도 1이다.
    static int32 Amount(float brush, float strength) noexcept;

    // source에서 amount만큼 올리거나 내린 값이다. 올림은 current보다 낮아지지 않고 내림은
    // 높아지지 않는다. amount는 0 이상이다.
    static uint8 Raise(uint8 source, uint8 current, int32 amount) noexcept;
    static uint8 Lower(uint8 source, uint8 current, int32 amount) noexcept;

    // Use Target Value의 목표 weight다. 1보다 큰 값은 255다.
    static uint8 TargetWeight(float targetValue) noexcept;

    // current를 target 쪽으로 amount(0–1로 자른다)의 비율만큼 옮긴다. amount가 0보다 크면 적어도
    // 1은 움직여 끝내 target에 닿는다.
    static uint8 Approach(uint8 current, uint8 target, float amount) noexcept;

    // 잡음을 더한다. sample은 TerrainSculpt::SampleNoise의 값이고 amplitude는 weight 단위다.
    static uint8 AddNoise(uint8 current, float sample, float amplitude,
                          TerrainNoiseMode mode) noexcept;

    // 목표 값을 쓰는 잡음이다. 잡음 무늬에 targetValue를 곱한 weight로 amount만큼 옮긴다. Add는
    // 올리기만, Subtract는 내리기만 한다.
    static uint8 ApproachNoise(uint8 current, float sample, float targetValue, float amount,
                               TerrainNoiseMode mode) noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
