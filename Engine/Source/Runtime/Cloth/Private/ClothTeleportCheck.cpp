#include <Cloth/ClothTeleportCheck.h>

#include <Core/Math/MathUtility.h>

namespace rocks {

float ClothTeleportCosine(float degrees) noexcept {
    return degrees > 0.0f ? math::Cos(math::DegreesToRadians(degrees)) : 1.0f;
}

float ClothTeleportDistanceSquared(float distance) noexcept {
    return distance > 0.0f ? distance * distance : 0.0f;
}

ClothTeleportMode ClothCalculateTeleport(ClothTeleportMode mode, const Mat4d& current,
                                         const Mat4d& previous,
                                         const ClothTeleportThresholds& thresholds,
                                         const ClothTeleportOverride& cvars) noexcept {
    bool reset = thresholds.resetAfterTeleport;
    float distanceSquared = thresholds.distanceSquared;
    float cosine = thresholds.cosine;
    if (cvars.enabled) {
        reset = cvars.resetAfterTeleport;
        distanceSquared = ClothTeleportDistanceSquared(cvars.distance);
        // UE :28–31: > 0 검사 없이 cos이다(음수 각도도 판정을 켠다).
        cosine = math::Cos(math::DegreesToRadians(cvars.rotationDegrees));
    }

    const ClothTeleportMode teleport =
        reset ? ClothTeleportMode::TeleportAndReset : ClothTeleportMode::Teleport;
    if (distanceSquared > 0.0f && mode == ClothTeleportMode::None) {
        const Vec3d delta = previous.GetTranslation() - current.GetTranslation();
        const auto travelled =
            static_cast<float>(delta.x * delta.x + delta.y * delta.y + delta.z * delta.z);
        if (travelled > distanceSquared) {
            mode = teleport;
        }
    }

    if (cosine < 1.0f && mode == ClothTeleportMode::None) {
        auto inverse = previous.TryInverse();
        const Mat4d relative = current * (inverse ? inverse.Value() : Mat4d::Identity());
        const auto trace =
            static_cast<float>(relative.At(0, 0) + relative.At(1, 1) + relative.At(2, 2));
        const float cosineTheta = (trace - 1.0f) / 2.0f;
        if (cosineTheta < cosine) {
            mode = teleport;
        }
    }

    return mode;
}

} // namespace rocks
