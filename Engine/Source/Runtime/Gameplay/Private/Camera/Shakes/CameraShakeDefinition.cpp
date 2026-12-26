#include <Core/Math/MathUtility.h>
#include <Gameplay/Camera/Shakes/CameraShakeDefinition.h>

namespace rocks {

namespace {

bool FiniteOscillator(const CameraShakeOscillator& oscillator) noexcept {
    return math::IsFinite(oscillator.amplitude) && math::IsFinite(oscillator.frequency);
}

bool ValidPatternSettings(const CameraShakePatternSettings& settings) noexcept {
    return math::IsFinite(settings.duration) && math::IsFinite(settings.blendInTime) &&
           math::IsFinite(settings.blendOutTime) &&
           math::IsFinite(settings.locationAmplitudeMultiplier) &&
           math::IsFinite(settings.locationFrequencyMultiplier) &&
           math::IsFinite(settings.rotationAmplitudeMultiplier) &&
           math::IsFinite(settings.rotationFrequencyMultiplier) && FiniteOscillator(settings.x) &&
           FiniteOscillator(settings.y) && FiniteOscillator(settings.z) &&
           FiniteOscillator(settings.pitch) && FiniteOscillator(settings.yaw) &&
           FiniteOscillator(settings.roll) && FiniteOscillator(settings.fov);
}

} // namespace

bool CanStartCameraShake(const CameraShakeDefinition& definition) noexcept {
    for (const CameraShakePatternSettings& settings : definition.patterns) {
        if (!ValidPatternSettings(settings)) {
            return false;
        }
    }

    return !definition.patterns.IsEmpty();
}

} // namespace rocks
