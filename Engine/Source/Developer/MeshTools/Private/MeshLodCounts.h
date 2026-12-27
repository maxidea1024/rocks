#pragma once

#include <Core/Math/MathUtility.h>
#include <MeshSource/MeshSourceData.h>

// 쿠킹한 LOD의 크기를 어림하는 식이다(Docs/Design/MeshEditor 18.2절 4). LOD 편집이 축소 비율을 새
// 기준에 맞출 때 쓴다. 정적·스킨 메시가 함께 쓴다.
namespace rocks::mesh_lod_counts {

// LOD 하나의 삼각형·정점 수다.
struct LodCounts {
    double triangles = 0.0;
    double vertices = 0.0;
};

inline LodCounts CountsOf(const MeshSourceData& data) noexcept {
    return LodCounts{static_cast<double>(data.triangleCount),
                     static_cast<double>(data.vertexCount)};
}

// 수 count에 비율과 최대 수를 적용했을 때 남는 몫이다.
inline double KeptFraction(double count, float percent, uint32 maximum) noexcept {
    const double kept =
        math::Min(count * static_cast<double>(percent), static_cast<double>(maximum));
    return count > 0.0 ? math::Clamp(kept / count, 0.0, 1.0) : 1.0;
}

// 기준의 수가 before에서 after로 바뀔 때 결과의 수가 남는 비율이다.
inline float RescalePercent(float percent, double before, double after) noexcept {
    if (before <= 0.0 || after <= 0.0) {
        return percent;
    }

    return static_cast<float>(math::Min(1.0, static_cast<double>(percent) * before / after));
}

} // namespace rocks::mesh_lod_counts
