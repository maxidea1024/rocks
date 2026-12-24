#include <IgnisCore/Estimate/BakeVolumeSh.h>

#include <Core/Math/MathUtility.h>

namespace rocks::ignis {

void BakeVolumeSh::Add(const BakeVolumeSh& other) noexcept {
    for (uint32 index = 0; index < VolumeLightmapShCoefficientCount; ++index) {
        coefficients[index] += other.coefficients[index];
    }
}

void BakeVolumeSh::AddRadiance(const Vec3& direction, const Vec3& weightedRadiance) noexcept {
    // 띠 0–2의 기저 상수다(UE SHBasisFunction3 — SHCommon.ush).
    constexpr float Band0 = 0.282095f;
    constexpr float Band1 = 0.488603f;
    constexpr float Band2 = 1.092548f;
    constexpr float Band2Zonal = 0.315392f;
    constexpr float Band2Square = 0.546274f;
    const Vec3& d = direction;
    const float basis[VolumeLightmapShCoefficientCount] = {Band0,
                                                           -Band1 * d.y,
                                                           Band1 * d.z,
                                                           -Band1 * d.x,
                                                           Band2 * d.x * d.y,
                                                           -Band2 * d.y * d.z,
                                                           Band2Zonal * (3.0f * d.z * d.z - 1.0f),
                                                           -Band2 * d.x * d.z,
                                                           Band2Square * (d.x * d.x - d.y * d.y)};
    for (uint32 index = 0; index < VolumeLightmapShCoefficientCount; ++index) {
        coefficients[index] += weightedRadiance * basis[index];
    }
}

bool BakeVolumeSh::IsFinite() const noexcept {
    for (const Vec3& value : coefficients) {
        if (!math::IsFinite(value.x) || !math::IsFinite(value.y) || !math::IsFinite(value.z)) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::ignis
