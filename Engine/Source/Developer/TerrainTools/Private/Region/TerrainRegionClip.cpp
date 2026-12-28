// 복사한 지형 부분(Docs/Design/Terrain 8.9.7절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Math/MathUtility.h>
#include <TerrainTools/Region/TerrainRegionClip.h>

namespace rocks {

namespace {

// 이보다 좁은 높이는 펴지 않는다(UE KINDA_SMALL_NUMBER).
constexpr double RegionClipMinRange = 1.0e-4;

// NaN도 거짓이다.
bool RegionClipIsUnit(const Array<float>& values) noexcept {
    for (const float value : values) {
        if (!(value >= 0.0f && value <= 1.0f)) {
            return false;
        }
    }

    return true;
}

} // namespace

bool TerrainRegionClip::IsValid() const noexcept {
    const bool hasSize =
        samples.x > 0 && samples.y > 0 && samples.x <= MaxSide && samples.y <= MaxSide &&
        static_cast<int64>(samples.x) * static_cast<int64>(samples.y) <= MaxSamples;
    if (!hasSize || !math::IsFinite(size.x) || !math::IsFinite(size.y) || !math::IsFinite(size.z) ||
        !(size.x > 0.0) || !(size.y > 0.0) || !(size.z > 0.0)) {
        return false;
    }

    const usize count = static_cast<usize>(samples.x) * static_cast<usize>(samples.y);
    if (heights.Size() != count || (!ratios.IsEmpty() && ratios.Size() != count) ||
        layers.Size() > MaxLayers) {
        return false;
    }

    for (usize index = 0; index < layers.Size(); ++index) {
        const TerrainRegionClipLayer& layer = layers[index];
        if (layer.layerInfo.IsNull() ||
            (!layer.weights.IsEmpty() && layer.weights.Size() != count)) {
            return false;
        }

        for (usize before = 0; before < index; ++before) {
            if (layers[before].layerInfo == layer.layerInfo) {
                return false;
            }
        }
    }

    return RegionClipIsUnit(heights) && RegionClipIsUnit(ratios);
}

Optional<TerrainRegionHeightFit> TerrainRegionClip::FitHeights() const noexcept {
    double low = 1.0;
    double high = 0.0;
    for (usize index = 0; index < heights.Size(); ++index) {
        if (RatioAt(index) > 0.0f) {
            low = math::Min(low, static_cast<double>(heights[index]));
            high = math::Max(high, static_cast<double>(heights[index]));
        }
    }

    if (!(high > low + RegionClipMinRange)) {
        return NullOpt;
    }

    TerrainRegionHeightFit fit;
    fit.base = low;
    fit.scale = 1.0 / (high - low);
    return fit;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
