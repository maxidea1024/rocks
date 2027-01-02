// 눈과 잎이 놓이는 법(Docs/Design/Foliage 16.5절 — UE GetPhyllotaxyAngle).
#include "PlantPhyllotaxy.h"

#include <Core/Math/MathUtility.h>

namespace rocks::plant {

namespace {

float SpiralDegrees(PlantSpiralForm form) noexcept {
    switch (form) {
    case PlantSpiralForm::Distichous:
        return 180.0f;
    case PlantSpiralForm::Tristichous:
        return 120.0f;
    case PlantSpiralForm::Pentastichous:
        return 144.0f;
    case PlantSpiralForm::Octastichous:
        return 135.0f;
    case PlantSpiralForm::Parastichous:
        break;
    }

    return 0.0f;
}

float PhyllotaxyDegrees(const PlantPhyllotaxySettings& settings) noexcept {
    switch (settings.type) {
    case PlantPhyllotaxyType::Alternate:
        return 180.0f;
    case PlantPhyllotaxyType::Decussate:
    case PlantPhyllotaxyType::Whorled:
        return 90.0f;
    case PlantPhyllotaxyType::Spiral:
        return SpiralDegrees(settings.form);
    case PlantPhyllotaxyType::Opposite:
        break;
    }

    return 0.0f;
}

} // namespace

float PhyllotaxyTurn(const PlantPhyllotaxySettings& settings) noexcept {
    return math::DegreesToRadians(PhyllotaxyDegrees(settings) + settings.additionalAngle);
}

int32 PhyllotaxyCount(const PlantPhyllotaxySettings& settings, const PlantRandom& random,
                      uint64 key, PlantRandomUse use, uint32 index) noexcept {
    switch (settings.type) {
    case PlantPhyllotaxyType::Alternate:
    case PlantPhyllotaxyType::Spiral:
        return 1;
    case PlantPhyllotaxyType::Whorled:
        return random.Count(key, use, settings.minBuds, settings.maxBuds, index);
    case PlantPhyllotaxyType::Opposite:
    case PlantPhyllotaxyType::Decussate:
        break;
    }

    return 2;
}

Quat FlattenTurn(const PlantPhyllotaxySettings& settings, const Vec3& apical, const Vec3& up,
                 const Vec3& side) noexcept {
    if (settings.flatten <= 0.0f) {
        return Quat::Identity();
    }

    const float along = Dot(side, up);
    const float amount = Dot(side, Cross(apical, up)) < 0.0f ? -along : along;
    return TurnAbout(apical, math::DegreesToRadians(settings.flatten * 90.0f) * amount);
}

} // namespace rocks::plant
