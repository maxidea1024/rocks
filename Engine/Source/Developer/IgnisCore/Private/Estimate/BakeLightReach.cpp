#include <IgnisCore/Estimate/BakeLightReach.h>

namespace rocks::ignis {

bool DoesBakeLightReach(const BakeLightEmitter& emitter, const Vec3& point) noexcept {
    const BakeLight& light = *emitter.light;
    if (light.type == BakeLightType::Directional) {
        return true;
    }

    const Vec3d offset = Vec3d(point) - emitter.position;
    const double radius = light.attenuationRadius;
    if (offset.LengthSquared() > radius * radius) {
        return false;
    }

    const double forward = Dot(offset, emitter.normal);
    switch (light.type) {
    case BakeLightType::Spot:
        return forward >= emitter.cosOuterCone * offset.Length();
    case BakeLightType::Rect:
        return forward >= 0.0;
    case BakeLightType::Directional:
    case BakeLightType::Point:
        break;
    }

    return true;
}

} // namespace rocks::ignis
