#include <IgnisCore/Estimate/BakeLightCenter.h>

#include <Core/Math/MathUtility.h>

namespace rocks::ignis {

namespace BakeLightCenter_cpp {

double Clamp(double value, double low, double high) noexcept {
    return math::Min(math::Max(value, low), high);
}

// 광원 선분에서 가장 가까운 점이다(UE FPointLight::LightCenterPosition).
Vec3d CenterOfLine(const BakeLightEmitter& emitter, const Vec3d& toLight,
                   const Vec3d& normal) noexcept {
    const double facing = Dot(normal, emitter.tangent);
    const Vec3d along = facing < 0.0 ? -emitter.tangent : emitter.tangent;
    double offset = Dot(toLight, along);
    // 선분이 표면과 나란하면 반구로 자를 것이 없다.
    if (facing != 0.0) {
        offset = math::Min(offset, Dot(normal, toLight) / math::Abs(facing));
    }

    const double half = 0.5 * emitter.light->sourceLength;
    return emitter.position - along * Clamp(offset, -half, half);
}

// 사각형의 가장 가까운 점과 반대점으로 가는 방향의 이등분선이 면과 만나는 점이다(UE
// FRectLight::LightCenterPosition).
Vec3d CenterOfRect(const BakeLightEmitter& emitter, const Vec3d& point,
                   const Vec3d& toLight) noexcept {
    const double halfX = 0.5 * emitter.light->sourceWidth;
    const double halfY = 0.5 * emitter.light->sourceHeight;
    const Vec3d closest =
        toLight + emitter.bitangent * Clamp(-Dot(emitter.bitangent, toLight), -halfX, halfX) +
        emitter.tangent * Clamp(-Dot(emitter.tangent, toLight), -halfY, halfY);
    const Vec3d opposite = toLight * 2.0 - closest;
    const Vec3d middle =
        (closest.NormalizedOr(Vec3d()) + opposite.NormalizedOr(Vec3d())).NormalizedOr(Vec3d());
    const double depth = Dot(emitter.normal, toLight);
    const double slope = Dot(emitter.normal, middle);
    // 점이 광원 면 위에 있으면 만나는 점이 없다.
    return depth < 0.0 && slope < 0.0 ? point + middle * (depth / slope) : emitter.position;
}

} // namespace BakeLightCenter_cpp

BakeLightTarget BakeLightCenter(const BakeLightEmitter& emitter, const Vec3& point,
                                const Vec3& normal) noexcept {
    using namespace BakeLightCenter_cpp;
    const BakeLight& light = *emitter.light;
    if (light.type == BakeLightType::Directional) {
        return BakeLightTarget{-emitter.normal, true};
    }

    const Vec3d from(point);
    const Vec3d toLight = emitter.position - from;
    if (light.type == BakeLightType::Rect) {
        return BakeLightTarget{CenterOfRect(emitter, from, toLight), false};
    }

    return BakeLightTarget{light.sourceLength > 0.0f ? CenterOfLine(emitter, toLight, Vec3d(normal))
                                                     : emitter.position,
                           false};
}

} // namespace rocks::ignis
