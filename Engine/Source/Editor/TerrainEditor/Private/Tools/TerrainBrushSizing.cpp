// 키와 끌기로 붓 값을 바꾸는 계산(Docs/Design/Terrain 8.9.3절).
#include "TerrainBrushSizing.h"

#include <Core/Math/MathUtility.h>
#include <TerrainTools/World/TerrainSculptValues.h>

namespace rocks {

namespace {

constexpr float BrushSizingRatio = 0.05f;
constexpr float BrushSizingRadiusStep = 1.0f;
constexpr float BrushSizingFractionStep = 0.05f;
constexpr float BrushSizingRotationStep = 10.0f;
constexpr float BrushSizingRotationLimit = 180.0f;

// 비율만큼 바꾼 값과 least만큼 바꾼 값 가운데 더 많이 바뀐 것이다.
float BrushSizingStep(float value, bool increases, float least) noexcept {
    return increases ? math::Max(value * (1.0f + BrushSizingRatio), value + least)
                     : math::Min(value * (1.0f - BrushSizingRatio), value - least);
}

} // namespace

float TerrainBrushSizing::Radius(float radius, bool increases, float most) noexcept {
    return math::Clamp(BrushSizingStep(radius, increases, BrushSizingRadiusStep), MinRadius,
                       math::Max(most, MinRadius));
}

float TerrainBrushSizing::Falloff(float falloff, bool increases) noexcept {
    return math::Clamp(BrushSizingStep(falloff, increases, BrushSizingFractionStep), 0.0f, 1.0f);
}

float TerrainBrushSizing::Strength(float strength, bool increases) noexcept {
    return math::Clamp(BrushSizingStep(strength, increases, BrushSizingFractionStep), MinStrength,
                       TerrainSculptValues::MaxStrength);
}

float TerrainBrushSizing::Rotation(float degrees, bool increases) noexcept {
    return increases
               ? math::Max(degrees,
                           math::Min(degrees + BrushSizingRotationStep, BrushSizingRotationLimit))
               : math::Min(degrees,
                           math::Max(degrees - BrushSizingRotationStep, -BrushSizingRotationLimit));
}

float TerrainBrushSizing::RampWidth(float width, bool increases) noexcept {
    const float next = math::Clamp(BrushSizingStep(width, increases, BrushSizingRadiusStep),
                                   MinRampWidth, MaxRampWidth);
    const float rounded = math::Floor(next + 0.5f);
    return increases ? math::Max(width, rounded) : rounded;
}

} // namespace rocks
