#include <TerrainTools/Spline/TerrainSplineModulation.h>

#include <Core/Math/MathUtility.h>

// spline 감쇠의 변조다(Docs/Design/Terrain 8.12.3절 — UE FModulateAlpha::Modulate).
namespace rocks {

namespace {

// 한 축에서 읽을 두 점과 사이 비율이다.
struct ModulationTap {
    int32 low = 0;
    int32 high = 0;
    float ratio = 0.0f;
};

ModulationTap ModulationTapAt(int32 vertex, int32 size, float inverseTiling) noexcept {
    const float extent = static_cast<float>(size);
    const float turns = static_cast<float>(vertex) / (extent * inverseTiling);
    const float at = (turns - math::Floor(turns)) * extent;
    ModulationTap tap;
    // 반올림으로 크기와 같아져도 배열 안이다.
    tap.low = math::Clamp(math::FloorToInt32(at), 0, size - 1);
    tap.high = math::Clamp(math::CeilToInt32(at), 0, size - 1);
    tap.ratio = at - static_cast<float>(tap.low);
    return tap;
}

} // namespace

bool TerrainSplineModulation::IsValid() const noexcept {
    return size.x > 0 && size.y > 0 &&
           samples.Size() == static_cast<usize>(size.x) * static_cast<usize>(size.y);
}

bool TerrainSplineModulation::HasBadTiling() const noexcept {
    return !math::IsFinite(tiling) || math::Abs(tiling) <= MinTiling;
}

float TerrainSplineModulation::Modulate(float alpha, IntVec2 vertex) const noexcept {
    const float inverseTiling = 1.0f / tiling;
    const ModulationTap x = ModulationTapAt(vertex.x, size.x, inverseTiling);
    const ModulationTap y = ModulationTapAt(vertex.y, size.y, inverseTiling);
    const auto sample = [this](int32 column, int32 row) noexcept {
        return samples[static_cast<usize>(row) * static_cast<usize>(size.x) +
                       static_cast<usize>(column)];
    };
    const auto mix = [](float from, float to, float ratio) noexcept {
        return from + ratio * (to - from);
    };
    const float top = mix(sample(x.low, y.low), sample(x.high, y.low), x.ratio);
    const float bottom = mix(sample(x.low, y.high), sample(x.high, y.high), x.ratio);
    const float modulated = alpha + (mix(top, bottom, y.ratio) - bias) * scale;
    // 유한하지 않은 값은 0이다.
    return modulated > 0.0f ? math::Min(modulated, 1.0f) : 0.0f;
}

} // namespace rocks
