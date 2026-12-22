#include <Platform/Memory.h>
#include <Base/Types.h>
#include <Core/Math/MathUtility.h>
#include <IgnisCore/Estimate/BakeRayOffset.h>

namespace rocks::ignis {

Vec3 OffsetBakeRayOrigin(const Vec3& position, float hitDistance, const Vec3& normal) noexcept {
    constexpr float MinimumOffset = 1.0f / 256.0f;
    constexpr uint32 OffsetUlps = 16;
    const float reference = math::Max(math::Max(math::Abs(position.x), math::Abs(position.y)),
                                      math::Max(math::Abs(position.z), math::Abs(hitDistance)));
    const float raised =
        platform::BitCast<float>(platform::BitCast<uint32>(reference) + OffsetUlps);
    return position + normal * math::Max(MinimumOffset, raised - reference);
}

} // namespace rocks::ignis
