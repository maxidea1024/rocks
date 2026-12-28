// Sculpt 도구 설정의 검사(Docs/Design/Terrain 8.9.2절).
#include <Core/Math/MathUtility.h>
#include <TerrainTools/World/TerrainSculptValues.h>

namespace rocks {

bool TerrainSculptValues::IsValid() const noexcept {
    const float values[] = {
        strength,         brushRadius, brushFalloff,      detailScale,       flattenHeight,
        terraceInterval,  noiseScale,  terraceSmoothness, erosionNoiseScale, sedimentCapacity,
        hydroDetailScale, rainScale,   rampWidth,         rampSideFalloff};
    for (const float value : values) {
        if (!math::IsFinite(value)) {
            return false;
        }
    }

    return brushRadius > 0.0f && brushFalloff >= 0.0f && brushFalloff <= 1.0f &&
           noiseScale >= MinNoiseScale && erosionNoiseScale >= MinNoiseScale &&
           rainScale >= MinNoiseScale && rampWidth > 0.0f && rampSideFalloff >= 0.0f &&
           rampSideFalloff <= 1.0f;
}

TerrainSculptValues TerrainSculptValues::Clamped() const noexcept {
    TerrainSculptValues clamped = *this;
    clamped.strength = math::Clamp(strength, 0.0f, MaxStrength);
    clamped.brushRadius = math::Clamp(brushRadius, MinBrushRadius, MaxBrushRadius);
    clamped.brushFalloff = math::Clamp(brushFalloff, 0.0f, 1.0f);
    clamped.smoothRadius = math::Clamp(smoothRadius, MinSmoothRadius, MaxSmoothRadius);
    clamped.detailScale = math::Clamp(detailScale, 0.0f, MaxDetailScale);
    clamped.noiseScale = math::Clamp(noiseScale, MinNoiseScale, MaxNoiseScale);
    clamped.erosionThreshold = math::Clamp(erosionThreshold, 0, MaxErosionThreshold);
    clamped.erosionIterations =
        math::Clamp(erosionIterations, MinErosionIterations, MaxErosionIterations);
    clamped.erosionNoiseScale = math::Clamp(erosionNoiseScale, MinNoiseScale, MaxNoiseScale);
    clamped.rainAmount = math::Clamp(rainAmount, MinRainAmount, MaxRainAmount);
    clamped.sedimentCapacity =
        math::Clamp(sedimentCapacity, MinSedimentCapacity, MaxSedimentCapacity);
    clamped.hydroIterations =
        math::Clamp(hydroIterations, MinErosionIterations, MaxErosionIterations);
    clamped.rainScale = math::Clamp(rainScale, MinNoiseScale, MaxNoiseScale);
    clamped.hydroDetailScale = math::Clamp(hydroDetailScale, 0.0f, MaxDetailScale);
    clamped.rampWidth = math::Max(rampWidth, MinRampWidth);
    clamped.rampSideFalloff = math::Clamp(rampSideFalloff, 0.0f, 1.0f);
    return clamped;
}

} // namespace rocks
