#pragma once

#include <Attenuation/AttenuationTypes.h>
#include <Audio/DistanceAttenuation.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>

namespace rocks {

struct TangentCurve;

// 모양 감쇠의 계산이 받는 값이다(Docs/Design/InputActions 10.2절, UE FBaseAttenuationSettings).
// 거리는 cm, 각도는 도다.
//
// 사용 예:
//   ShapeAttenuation attenuation;
//   attenuation.shapeExtents = Vec3(200.0f, 0.0f, 0.0f);
//   attenuation.distance.falloffDistance = 1000.0f;
//   const float strength = EvaluateShapeAttenuation(attenuation, player, source, rotation, 1.0f);
struct ShapeAttenuation {
    audio::DistanceAttenuationSettings distance;
    AttenuationShape shape = AttenuationShape::Sphere;
    Vec3 shapeExtents = Vec3(DefaultShapeAttenuationRadius, 0.0f, 0.0f);
    // 원뿔의 원점을 앞의 반대쪽으로 미는 거리와, 원점 둘레에 더하는 구의 반경과 falloff다.
    float coneOffset = 0.0f;
    float coneSphereRadius = 0.0f;
    float coneSphereFalloffDistance = 0.0f;
    // distance.model이 Custom일 때의 커브다(X = falloff로 나눈 거리). 빌린 것이라 계산하는 동안
    // 살아 있어야 한다. null이면 세기가 0이다.
    const TangentCurve* customCurve = nullptr;
};

// 계산할 수 있는 값인지 본다. 오류: 비유한 값, 음수 거리와 크기, 180도를 넘는 원뿔 각도, 0보다 큰
// dB, 모르는 열거형 값은 InvalidArgument다. 커브의 유무는 보지 않는다.
ROCKS_ATTENUATION_API Result<void>
ValidateShapeAttenuation(const ShapeAttenuation& attenuation) noexcept;

// 거리 모델의 세기([0, 1])다(UE AttenuationEval — Attenuation.cpp:170–258). falloff는 1 미만이면
// 1이고, 거리에 scale을 곱한다. 사용자 커브에는 음수 거리(Capsule 안쪽, Cone의 각도 안)도 그대로
// 넘긴다.
ROCKS_ATTENUATION_API float EvaluateAttenuationModel(const ShapeAttenuation& attenuation,
                                                     float distance, float falloff,
                                                     float scale) noexcept;

// point에서의 세기([0, 1])다(UE Evaluate — Attenuation.cpp:138–330). source와 sourceRotation은
// 감쇠의 중심이 있는 월드 자리다. 스케일은 쓰지 않는다. scale은 거리에 곱하는 값이고,
// distance.distanceScale은 이 함수가 보지 않는다(부르는 쪽이 scale에 넣는다).
ROCKS_ATTENUATION_API float EvaluateShapeAttenuation(const ShapeAttenuation& attenuation,
                                                     const Vec3d& point, const Vec3d& source,
                                                     const Quatd& sourceRotation,
                                                     float scale) noexcept;

// 모양 밖에서 세기가 0에 가까워지는 거리(cm — UE GetMaxFalloffDistance, Attenuation.cpp:61–136)다.
// 끝나지 않는 감쇠면 maxWorldDistance다.
ROCKS_ATTENUATION_API float MaxFalloffDistance(const ShapeAttenuation& attenuation,
                                               float maxWorldDistance) noexcept;

// 모양의 가장 큰 반경(cm — UE GetMaxDimension의 모양 항)이다. 원뿔에 더한 구는 보지 않는다(UE와
// 같다).
ROCKS_ATTENUATION_API float ShapeRadius(const ShapeAttenuation& attenuation) noexcept;

} // namespace rocks
