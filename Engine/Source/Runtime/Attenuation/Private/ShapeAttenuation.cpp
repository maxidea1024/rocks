#include <Attenuation/ShapeAttenuation.h>
#include <Core/Math/IntersectionDistance.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Shapes.h>
#include <Curves/TangentCurve.h>
#include <Platform/PlatformMath.h>

// 모양 감쇠의 계산이다(Docs/Design/InputActions 10.2절, AudioSystem 3.42.2절). 식과 연산 순서는
// UE 5.8을 따른다(인용은 함수마다).
namespace rocks {

namespace {

using platform::PlatformMath;

// UE MinAttenuationValue(Attenuation.cpp:12)다.
constexpr float MinAttenuationValue = 1.0e-3f;
// UE MinAttenuationValueDb(Attenuation.cpp:13)와 NaturalSound 감쇠 dB 상한(0으로 나누지 않게)이다.
constexpr float AudibleAttenuationFloorDb = -60.0f;
constexpr float MaxNaturalSoundAttenuationDb = -1.0e-4f;

bool IsNonNegative(float value) noexcept {
    return math::IsFinite(value) && value >= 0.0f;
}

Vec3 ToFloat(const Vec3d& value) noexcept {
    return Vec3(static_cast<float>(value.x), static_cast<float>(value.y),
                static_cast<float>(value.z));
}

// 점과 원점 중심 상자 [−extents, +extents] 사이 거리²다(UE ComputeSquaredDistanceFromBoxToPoint —
// Core 거리 질의, 값은 ValidateShapeAttenuation이 유한·0 이상으로 지켰다).
float BoxDistanceSquared(const Vec3& extents, const Vec3& point) noexcept {
    auto squared = TryDistanceSquared(Box<float>(-extents, extents), point);
    return squared ? squared.Value() : 0.0f;
}

// 점과 선분 사이 거리다(UE FMath::PointDistToSegment — Core 거리 질의).
float PointSegmentDistance(const Vec3& point, const Vec3& start, const Vec3& end) noexcept {
    auto squared = TryDistanceSquared(Segment<float>(start, end), point);
    return squared ? PlatformMath::Sqrt(squared.Value()) : 0.0f;
}

} // namespace

Result<void> ValidateShapeAttenuation(const ShapeAttenuation& attenuation) noexcept {
    const audio::DistanceAttenuationSettings& distance = attenuation.distance;
    const Vec3& extents = attenuation.shapeExtents;
    const bool distanceValid =
        IsNonNegative(distance.falloffDistance) && IsNonNegative(distance.distanceScale) &&
        math::IsFinite(distance.naturalSoundAttenuationDb) &&
        distance.naturalSoundAttenuationDb <= 0.0f &&
        distance.model <= audio::DistanceAttenuationModel::Custom &&
        distance.naturalSoundFalloffMode <= audio::NaturalSoundFalloffMode::Continues;
    const bool shapeValid = attenuation.shape <= AttenuationShape::Cone &&
                            IsNonNegative(extents.x) && IsNonNegative(extents.y) &&
                            IsNonNegative(extents.z) && IsNonNegative(attenuation.coneOffset) &&
                            IsNonNegative(attenuation.coneSphereRadius) &&
                            IsNonNegative(attenuation.coneSphereFalloffDistance);
    const bool anglesValid =
        attenuation.shape != AttenuationShape::Cone ||
        (extents.y <= MaxShapeAttenuationAngle && extents.z <= MaxShapeAttenuationAngle);
    return distanceValid && shapeValid && anglesValid
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::InvalidArgument);
}

float EvaluateAttenuationModel(const ShapeAttenuation& attenuation, float distance, float falloff,
                               float scale) noexcept {
    if (attenuation.distance.model == audio::DistanceAttenuationModel::Custom) {
        // UE Attenuation.cpp:245–248 — X축은 falloff로 정규화한 거리다.
        const float limit = math::Max(falloff, audio::MinFalloffDistance);
        const TangentCurve* curve = attenuation.customCurve;
        const float value = curve != nullptr ? curve->Evaluate(distance * scale / limit) : 0.0f;
        return math::Clamp(value, 0.0f, 1.0f);
    }

    // 음수 거리(Capsule 안쪽·Cone 각도 안)는 다른 모델에서 0과 결과가 같다(모두 1로 잘린다).
    audio::DistanceAttenuationSettings settings = attenuation.distance;
    settings.falloffDistance = math::Max(falloff, 0.0f);
    settings.distanceScale = scale;
    const float clamped = distance > 0.0f ? distance : 0.0f;
    auto gain = audio::EvaluateDistanceAttenuation(settings, clamped);
    return gain ? gain.Value() : 1.0f;
}

float EvaluateShapeAttenuation(const ShapeAttenuation& attenuation, const Vec3d& point,
                               const Vec3d& source, const Quatd& sourceRotation,
                               float scale) noexcept {
    const Vec3 extents = attenuation.shapeExtents;
    const float falloff = attenuation.distance.falloffDistance;
    const Vec3d relative = point - source;
    switch (attenuation.shape) {
    case AttenuationShape::Sphere: {
        const float distance = static_cast<float>(relative.Length()) - extents.x;
        return EvaluateAttenuationModel(attenuation, math::Max(distance, 0.0f), falloff, scale);
    }
    case AttenuationShape::Box: {
        // 중심의 지역 공간(회전만 — UE InverseTransformPositionNoScale)에서 잰다. 차단 경계에는
        // 거리 배수가 들어가지 않는다(Attenuation.cpp:260–269).
        const Vec3 local = ToFloat(sourceRotation.UnrotateVector(relative));
        const float squared = BoxDistanceSquared(extents, local);
        if (math::Abs(squared) <= math::SmallNumber<float> || squared < falloff * falloff) {
            return EvaluateAttenuationModel(attenuation, PlatformMath::Sqrt(squared), falloff,
                                            scale);
        }

        return 0.0f;
    }
    case AttenuationShape::Capsule: {
        // X = 반높이, Y = 반지름. 안쪽은 음수 거리다(Attenuation.cpp:271–292).
        const float halfHeight = extents.x;
        const float radius = extents.y;
        float distance = 0.0f;
        if (halfHeight <= radius) {
            distance = math::Max(static_cast<float>(relative.Length()) - radius, 0.0f);
        } else {
            const Vec3 axis = ToFloat(sourceRotation.RotateVector(Vec3d(0.0, 0.0, 1.0)));
            const Vec3 offset = axis * (halfHeight - radius);
            const Vec3 local = ToFloat(relative);
            distance = PointSegmentDistance(local, offset, -offset) - radius;
        }

        return EvaluateAttenuationModel(attenuation, distance, falloff, scale);
    }
    case AttenuationShape::Cone: {
        // X = 반경, Y = 반각, Z = 각도 falloff(Attenuation.cpp:294–330).
        const Vec3 forward = ToFloat(sourceRotation.RotateVector(Vec3d(1.0, 0.0, 0.0)));
        const Vec3 toPoint = ToFloat(relative) + forward * attenuation.coneOffset;
        const float length = toPoint.Length();
        float sphere = 0.0f;
        if (math::Abs(attenuation.coneSphereRadius) > math::SmallNumber<float>) {
            sphere = EvaluateAttenuationModel(
                attenuation, math::Max(length - attenuation.coneSphereRadius, 0.0f),
                attenuation.coneSphereFalloffDistance, scale);
        }

        if (attenuation.coneSphereRadius >= extents.x) {
            return sphere;
        }

        float gain = EvaluateAttenuationModel(attenuation, math::Max(length - extents.x, 0.0f),
                                              falloff, scale);
        if (gain > 0.0f) {
            // 원뿔 원점(방향 없음)은 원뿔 안으로 본다(Rocks — 3.42.2절, 7절).
            float theta = 0.0f;
            if (length > 0.0f) {
                const float cosine = math::Clamp(Dot(forward, toPoint) / length, -1.0f, 1.0f);
                theta = static_cast<float>(math::RadiansToDegrees(
                    math::Abs(PlatformMath::Acos(static_cast<double>(cosine)))));
            }

            gain *= EvaluateAttenuationModel(attenuation, theta - extents.y, extents.z, 1.0f);
        }

        return math::Max(gain, sphere);
    }
    }

    return 1.0f;
}

float MaxFalloffDistance(const ShapeAttenuation& attenuation, float maxWorldDistance) noexcept {
    const audio::DistanceAttenuationSettings& distance = attenuation.distance;
    if (!(distance.distanceScale > 0.0f)) {
        return maxWorldDistance;
    }

    float falloff = math::Max(distance.falloffDistance, audio::MinFalloffDistance);
    if (falloff > maxWorldDistance) {
        return maxWorldDistance;
    }

    switch (distance.model) {
    case audio::DistanceAttenuationModel::Custom: {
        // 마지막 키(Time > 0 중 가장 큰 Time)의 값이 0 근처면 그 지점, 아니면 끝나지 않는다
        // (Attenuation.cpp:72–101). 키가 없으면 마지막 Time이 0이다.
        float lastTime = 0.0f;
        float lastValue = 0.0f;
        if (const TangentCurve* curve = attenuation.customCurve) {
            for (const TangentCurveKey& key : curve->Keys()) {
                if (key.time > lastTime) {
                    lastTime = key.time;
                    lastValue = key.value;
                }
            }
        }

        if (math::Max(lastValue, 0.0f) <= MinAttenuationValue) {
            falloff *= lastTime;
        } else {
            return maxWorldDistance;
        }

        break;
    }
    case audio::DistanceAttenuationModel::NaturalSound:
        switch (distance.naturalSoundFalloffMode) {
        case audio::NaturalSoundFalloffMode::Hold:
            return maxWorldDistance;
        case audio::NaturalSoundFalloffMode::Continues:
            falloff = falloff * AudibleAttenuationFloorDb /
                      math::Min(distance.naturalSoundAttenuationDb, MaxNaturalSoundAttenuationDb);
            break;
        case audio::NaturalSoundFalloffMode::Silent:
            break;
        }

        break;
    case audio::DistanceAttenuationModel::Linear:
    case audio::DistanceAttenuationModel::Logarithmic:
    case audio::DistanceAttenuationModel::Inverse:
    case audio::DistanceAttenuationModel::LogReverse:
        break;
    }

    return falloff / distance.distanceScale;
}

float ShapeRadius(const ShapeAttenuation& attenuation) noexcept {
    const Vec3 extents = attenuation.shapeExtents;
    switch (attenuation.shape) {
    case AttenuationShape::Sphere:
    case AttenuationShape::Cone:
        return extents.x;
    case AttenuationShape::Box:
        return math::Max(extents.x, math::Max(extents.y, extents.z));
    case AttenuationShape::Capsule:
        return math::Max(extents.x, extents.y);
    }

    return extents.x;
}

} // namespace rocks
