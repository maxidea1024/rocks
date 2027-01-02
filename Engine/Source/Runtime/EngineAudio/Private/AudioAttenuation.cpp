#include <Attenuation/ShapeAttenuation.h>
#include <Core/Math/InterpTo.h>
#include <Core/Math/MathUtility.h>
#include <Audio/Panner.h>
#include <EngineAudio/AudioAttenuation.h>
#include <Platform/PlatformMath.h>

// 감쇠 순수 함수 구현이다(Docs/Design/AudioSystem 3.42절). 식과 연산 순서는 UE 5.8을 따른다(인용은
// 함수마다).
namespace rocks {

static_assert(static_cast<uint8>(SoundNonSpatializedMode::OmniDirectional) ==
              static_cast<uint8>(audio::AudioOmniMode::OmniDirectional));
static_assert(static_cast<uint8>(SoundNonSpatializedMode::Direct2D) ==
              static_cast<uint8>(audio::AudioOmniMode::Direct2D));
static_assert(static_cast<uint8>(SoundNonSpatializedMode::Surround2D) ==
              static_cast<uint8>(audio::AudioOmniMode::Surround2D));

static_assert(static_cast<uint8>(SoundAttenuationShape::Sphere) ==
              static_cast<uint8>(AttenuationShape::Sphere));
static_assert(static_cast<uint8>(SoundAttenuationShape::Capsule) ==
              static_cast<uint8>(AttenuationShape::Capsule));
static_assert(static_cast<uint8>(SoundAttenuationShape::Box) ==
              static_cast<uint8>(AttenuationShape::Box));
static_assert(static_cast<uint8>(SoundAttenuationShape::Cone) ==
              static_cast<uint8>(AttenuationShape::Cone));

namespace {

using platform::PlatformMath;

// UE BIG_NUMBER(로그 상한)다.
constexpr double LogRangeBigNumber = 3.4e+38;
// 방향이 없을 때의 방위각(도 — acos(0))이다.
constexpr float UndefinedDirectionAzimuth = 90.0f;
constexpr float FullAngleDegrees = 180.0f;

// UE FMath::GetMappedRangeValueClamped(입력 구간, 출력 구간, 값)이다.
float MapClamped(float inMin, float inMax, float outMin, float outMax, float value) noexcept {
    const float divisor = inMax - inMin;
    const float alpha = divisor != 0.0f ? math::Clamp((value - inMin) / divisor, 0.0f, 1.0f)
                                        : (value >= inMax ? 1.0f : 0.0f);
    return math::Lerp(outMin, outMax, alpha);
}

// UE Audio::GetLogFrequencyClamped(Dsp.h:334–355)다. 끝점은 범위 끝값, 사이는 로그 구간의 선형
// 사상을 exp한다(로그 하한·상한 보정 그대로).
float LogFrequencyClamped(float value, float domainMin, float domainMax, float rangeMin,
                          float rangeMax) noexcept {
    if (value <= domainMin) {
        return rangeMin;
    }

    if (value >= domainMax) {
        return rangeMax;
    }

    if (!math::IsFinite(value)) {
        return rangeMin;
    }

    const double logMin =
        math::Max(PlatformMath::Log(static_cast<double>(rangeMin)), math::SmallNumber<double>);
    const double logMax =
        math::Min(PlatformMath::Log(static_cast<double>(rangeMax)), LogRangeBigNumber);
    const double alpha = (static_cast<double>(value) - domainMin) /
                         (static_cast<double>(domainMax) - static_cast<double>(domainMin));
    return static_cast<float>(PlatformMath::Exp(logMin + (logMax - logMin) * alpha));
}

// 모양과 거리만 뽑은 값이다. 커브는 attenuation에서 빌린다.
ShapeAttenuation ShapeAttenuationOf(const SoundAttenuation& attenuation) noexcept {
    ShapeAttenuation shape;
    shape.distance = attenuation.distance;
    shape.shape = static_cast<AttenuationShape>(attenuation.shape);
    shape.shapeExtents = attenuation.shapeExtents;
    shape.coneOffset = attenuation.coneOffset;
    shape.coneSphereRadius = attenuation.coneSphereRadius;
    shape.coneSphereFalloffDistance = attenuation.coneSphereFalloffDistance;
    shape.customCurve = attenuation.customDistanceCurve.Get();
    return shape;
}

} // namespace

bool IsValidGlobalFocusSettings(const GlobalFocusSettings& settings) noexcept {
    const float values[] = {settings.focusAzimuthScale,  settings.nonFocusAzimuthScale,
                            settings.focusDistanceScale, settings.nonFocusDistanceScale,
                            settings.focusVolumeScale,   settings.nonFocusVolumeScale,
                            settings.focusPriorityScale, settings.nonFocusPriorityScale};
    for (const float value : values) {
        if (!math::IsFinite(value) || value < 0.0f) {
            return false;
        }
    }

    return true;
}

float EvaluateAttenuationModel(const SoundAttenuation& attenuation, float distance, float falloff,
                               float scale) noexcept {
    return EvaluateAttenuationModel(ShapeAttenuationOf(attenuation), distance, falloff, scale);
}

float EvaluateShapeAttenuation(const SoundAttenuation& attenuation, const Vec3d& listenerPosition,
                               const Vec3d& sourcePosition, const Quatd& sourceRotation,
                               float scale) noexcept {
    return EvaluateShapeAttenuation(ShapeAttenuationOf(attenuation), listenerPosition,
                                    sourcePosition, sourceRotation, scale);
}

float MaxFalloffDistance(const SoundAttenuation& attenuation, float maxWorldDistance) noexcept {
    return MaxFalloffDistance(ShapeAttenuationOf(attenuation), maxWorldDistance);
}

float ShapeRadius(const SoundAttenuation& attenuation) noexcept {
    return ShapeRadius(ShapeAttenuationOf(attenuation));
}

float AbsorptionFrequency(const SoundAttenuation& attenuation, float attenuationDistance,
                          bool highPass) noexcept {
    const float atMin =
        highPass ? attenuation.highPassFrequencyAtMin : attenuation.lowPassFrequencyAtMin;
    const float atMax =
        highPass ? attenuation.highPassFrequencyAtMax : attenuation.lowPassFrequencyAtMax;
    const float distanceMin = attenuation.absorptionDistanceMin;
    const float distanceMax = attenuation.absorptionDistanceMax;
    float frequency = 0.0f;
    if (atMin == atMax) {
        frequency = atMin;
    } else if (distanceMin == distanceMax) {
        frequency = attenuationDistance > distanceMin ? atMax : atMin;
    } else if (attenuation.absorptionMethod == SoundAbsorptionMethod::Linear) {
        frequency =
            attenuation.logFrequencyScaling
                ? LogFrequencyClamped(attenuationDistance, distanceMin, distanceMax, atMin, atMax)
                : MapClamped(distanceMin, distanceMax, atMin, atMax, attenuationDistance);
    } else {
        // 곡선 방법은 주파수를 순서 없는 범위로 본다(ActiveSound.cpp:1882–1903).
        const float low = math::Min(atMin, atMax);
        const float high = math::Max(atMin, atMax);
        const float alpha = math::Clamp(
            (attenuationDistance - distanceMin) / (distanceMax - distanceMin), 0.0f, 1.0f);
        const TangentCurve* curve = highPass ? attenuation.customHighPassAbsorptionCurve.Get()
                                             : attenuation.customLowPassAbsorptionCurve.Get();
        const float mapped =
            math::Clamp(curve != nullptr ? curve->Evaluate(alpha) : 0.0f, 0.0f, 1.0f);
        frequency = attenuation.logFrequencyScaling
                        ? LogFrequencyClamped(mapped, 0.0f, 1.0f, low, high)
                        : MapClamped(0.0f, 1.0f, low, high, mapped);
    }

    return math::Clamp(frequency, MinAttenuationFilterFrequency, MaxAttenuationFilterFrequency);
}

float PriorityAttenuationScale(const SoundAttenuation& attenuation,
                               float listenerDistance) noexcept {
    if (!attenuation.enablePriorityAttenuation) {
        return 1.0f;
    }

    float scale = 1.0f;
    if (attenuation.priorityAttenuationMethod == SoundPriorityAttenuationMethod::Manual) {
        scale = attenuation.manualPriorityAttenuation;
    } else {
        const float denominator = math::Max(attenuation.priorityAttenuationDistanceMax -
                                                attenuation.priorityAttenuationDistanceMin,
                                            math::SmallNumber<float>);
        const float alpha = math::Clamp(
            (listenerDistance - attenuation.priorityAttenuationDistanceMin) / denominator, 0.0f,
            1.0f);
        if (attenuation.priorityAttenuationMethod == SoundPriorityAttenuationMethod::Linear) {
            scale = math::Max(math::Lerp(attenuation.priorityAttenuationMin,
                                         attenuation.priorityAttenuationMax, alpha),
                              0.0f);
        } else {
            const TangentCurve* curve = attenuation.customPriorityAttenuationCurve.Get();
            scale = math::Max(curve != nullptr ? curve->Evaluate(alpha) : 0.0f, 0.0f);
        }
    }

    return math::Max(scale, 0.0f);
}

float FocusAzimuthDegrees(const Vec3d& listenerPosition, const Quatd& listenerRotation,
                          const Vec3d& sourcePosition) noexcept {
    const Vec3d toSound = sourcePosition - listenerPosition;
    const double length = toSound.Length();
    if (!(length > 0.0)) {
        return UndefinedDirectionAzimuth;
    }

    const Vec3d forward = listenerRotation.RotateVector(Vec3d(1.0, 0.0, 0.0));
    const double cosine = math::Clamp(Dot(forward, toSound / length), -1.0, 1.0);
    return static_cast<float>(math::RadiansToDegrees(PlatformMath::Acos(cosine)));
}

float FocusFactor(const SoundAttenuation& attenuation, const GlobalFocusSettings& global,
                  float azimuthDegrees) noexcept {
    const float focus =
        math::Clamp(global.focusAzimuthScale * attenuation.focusAzimuth, 0.0f, FullAngleDegrees);
    const float nonFocus = math::Clamp(global.nonFocusAzimuthScale * attenuation.nonFocusAzimuth,
                                       0.0f, FullAngleDegrees);
    if (focus != nonFocus) {
        return math::Clamp((azimuthDegrees - focus) / (nonFocus - focus), 0.0f, 1.0f);
    }

    return azimuthDegrees >= focus ? 1.0f : 0.0f;
}

FocusScales ComputeFocusScales(const SoundAttenuation& attenuation,
                               const GlobalFocusSettings& global, float factor) noexcept {
    FocusScales scales;
    scales.distance = math::Max(
        0.0f, math::Lerp(global.focusDistanceScale * attenuation.focusDistanceScale,
                         global.nonFocusDistanceScale * attenuation.nonFocusDistanceScale, factor));
    scales.priority = math::Max(
        0.0f, math::Lerp(global.focusPriorityScale * attenuation.focusPriorityScale,
                         global.nonFocusPriorityScale * attenuation.nonFocusPriorityScale, factor));
    scales.volume = math::Max(
        0.0f,
        math::Lerp(global.focusVolumeScale * attenuation.focusVolumeAttenuation,
                   global.nonFocusVolumeScale * attenuation.nonFocusVolumeAttenuation, factor));
    return scales;
}

float InterpolateFocusFactor(float current, float target, float deltaSeconds, float attackSpeed,
                             float releaseSpeed) noexcept {
    const float speed = target <= current ? attackSpeed : releaseSpeed;
    return math::FInterpTo(current, target, deltaSeconds, speed);
}

} // namespace rocks
