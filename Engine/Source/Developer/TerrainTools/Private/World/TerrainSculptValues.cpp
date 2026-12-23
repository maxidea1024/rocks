// Sculpt 도구 설정 값의 검사(Docs/Design/Terrain 8.9.2절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Math/MathUtility.h>
#include <TerrainTools/World/TerrainSculptValues.h>

namespace rocks {

bool TerrainSculptValues::IsValid() const noexcept {
    const float values[] = {strength,      brushRadius,     brushFalloff, detailScale,
                            flattenHeight, terraceInterval, noiseScale,   terraceSmoothness};
    for (const float value : values) {
        if (!math::IsFinite(value)) {
            return false;
        }
    }

    return brushRadius > 0.0f && brushFalloff >= 0.0f && brushFalloff <= 1.0f;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
