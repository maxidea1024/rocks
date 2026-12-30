// 붓 그림 설정의 검사(Docs/Design/Terrain 8.9.4절).
#include <Core/Math/MathUtility.h>
#include <TerrainTools/Brush/TerrainBrushImageValues.h>

namespace rocks {

bool TerrainBrushImageValues::IsValid() const noexcept {
    const float values[] = {scale, rotation, panU, panV, worldRotation, repeatSize};
    for (const float value : values) {
        if (!math::IsFinite(value)) {
            return false;
        }
    }

    return math::IsFinite(origin.x) && math::IsFinite(origin.y) && scale > 0.0f &&
           repeatSize > 0.0f;
}

TerrainBrushImageValues TerrainBrushImageValues::Clamped() const noexcept {
    TerrainBrushImageValues clamped = *this;
    clamped.scale = math::Clamp(scale, MinScale, MaxScale);
    clamped.rotation = math::Clamp(rotation, -MaxRotation, MaxRotation);
    clamped.panU = math::Clamp(panU, 0.0f, 1.0f);
    clamped.panV = math::Clamp(panV, 0.0f, 1.0f);
    clamped.worldRotation = math::Clamp(worldRotation, -MaxRotation, MaxRotation);
    // 위쪽 끝은 없다. NaN은 그대로 남는다.
    if (repeatSize < MinRepeatSize) {
        clamped.repeatSize = MinRepeatSize;
    }

    return clamped;
}

} // namespace rocks
