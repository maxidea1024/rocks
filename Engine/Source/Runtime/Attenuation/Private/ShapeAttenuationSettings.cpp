#include <Attenuation/ShapeAttenuationSettings.generated.h>
#include <Attenuation/ShapeAttenuationSettings.h>
#include <Object/ValueCopy.h>

// 저장하는 모양 감쇠 설정이다(Docs/Design/InputActions 10.2절).
namespace rocks {

static_assert(static_cast<uint8>(AttenuationModel::Linear) ==
              static_cast<uint8>(audio::DistanceAttenuationModel::Linear));
static_assert(static_cast<uint8>(AttenuationModel::Logarithmic) ==
              static_cast<uint8>(audio::DistanceAttenuationModel::Logarithmic));
static_assert(static_cast<uint8>(AttenuationModel::Inverse) ==
              static_cast<uint8>(audio::DistanceAttenuationModel::Inverse));
static_assert(static_cast<uint8>(AttenuationModel::LogReverse) ==
              static_cast<uint8>(audio::DistanceAttenuationModel::LogReverse));
static_assert(static_cast<uint8>(AttenuationModel::NaturalSound) ==
              static_cast<uint8>(audio::DistanceAttenuationModel::NaturalSound));
static_assert(static_cast<uint8>(AttenuationModel::Custom) ==
              static_cast<uint8>(audio::DistanceAttenuationModel::Custom));
static_assert(static_cast<uint8>(NaturalFalloffMode::Hold) ==
              static_cast<uint8>(audio::NaturalSoundFalloffMode::Hold));
static_assert(static_cast<uint8>(NaturalFalloffMode::Silent) ==
              static_cast<uint8>(audio::NaturalSoundFalloffMode::Silent));
static_assert(static_cast<uint8>(NaturalFalloffMode::Continues) ==
              static_cast<uint8>(audio::NaturalSoundFalloffMode::Continues));

ShapeAttenuation ShapeAttenuationSettings::View() const noexcept {
    ShapeAttenuation view;
    view.distance.model = static_cast<audio::DistanceAttenuationModel>(model);
    view.distance.falloffDistance = falloffDistance;
    view.distance.naturalSoundAttenuationDb = naturalSoundAttenuationDb;
    view.distance.naturalSoundFalloffMode =
        static_cast<audio::NaturalSoundFalloffMode>(naturalSoundFalloffMode);
    view.shape = shape;
    view.shapeExtents = shapeExtents;
    view.coneOffset = coneOffset;
    view.coneSphereRadius = coneSphereRadius;
    view.coneSphereFalloffDistance = coneSphereFalloffDistance;
    view.customCurve = &customCurve;
    return view;
}

Result<void> ShapeAttenuationSettings::TryCopyFrom(const ShapeAttenuationSettings& other) noexcept {
    return detail::TryCopyValue(*this, other, customCurve.GetAllocator());
}

} // namespace rocks
