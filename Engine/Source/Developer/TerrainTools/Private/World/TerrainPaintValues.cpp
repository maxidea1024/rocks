// 칠하기 도구의 설정 값(Docs/Design/Terrain 8.10.2절).
#include <Core/Math/MathUtility.h>
#include <TerrainTools/World/TerrainPaintValues.h>

namespace rocks {

bool TerrainPaintValues::IsValid() const noexcept {
    return math::IsFinite(strength) && math::IsFinite(targetValue) && math::IsFinite(brushRadius) &&
           math::IsFinite(brushFalloff) && strength >= 0.0f && targetValue >= 0.0f &&
           brushRadius > 0.0f && brushFalloff >= 0.0f && brushFalloff <= 1.0f;
}

TerrainPaintValues TerrainPaintValues::Clamped() const noexcept {
    TerrainPaintValues clamped = *this;
    clamped.strength = math::Clamp(strength, 0.0f, TerrainSculptValues::MaxStrength);
    clamped.targetValue = math::Clamp(targetValue, 0.0f, MaxTargetValue);
    clamped.brushRadius = math::Clamp(brushRadius, TerrainSculptValues::MinBrushRadius,
                                      TerrainSculptValues::MaxBrushRadius);
    clamped.brushFalloff = math::Clamp(brushFalloff, 0.0f, 1.0f);
    return clamped;
}

TerrainSculptValues
TerrainPaintValues::BrushValues(const TerrainSculptValues& shared) const noexcept {
    TerrainSculptValues values = shared;
    values.strength = strength;
    values.brushRadius = brushRadius;
    values.brushFalloff = brushFalloff;
    return values;
}

bool TerrainPaintValues::IsExclusive(bool isCtrlDown) const noexcept {
    switch (exclusiveMode) {
    case TerrainExclusivePaintMode::RequiresCtrl:
        return isCtrlDown;
    case TerrainExclusivePaintMode::RequiresNoCtrl:
        return !isCtrlDown;
    case TerrainExclusivePaintMode::Always:
        return true;
    case TerrainExclusivePaintMode::Never:
        break;
    }

    return false;
}

} // namespace rocks
