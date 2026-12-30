#pragma once

#include <Core/Math/Vector3.h>
#include <IgnisCore/Estimate/BakeLightHit.h>
#include <IgnisCore/Estimate/BakeLightSample.h>
#include <IgnisCore/Estimate/BakeLightUse.h>
#include <IgnisCore/Scene/BakeLight.h>

namespace rocks::ignis {

// 광원 하나를 표본할 수 있게 준비한 값이다(Docs/Design/Ignis 14.10.7절 — UE FPathTracingLight).
// 굽기 시작에 한 번 만들고 모든 표본이 읽는다.
//
// 수명: IES와 source texture를 복사하지 않으므로 원래 BakeLight(장면)가 더 오래 살아야 한다.
//
// 예:
//   const BakeLightEmitter emitter = MakeBakeLightEmitter(scene.lights[0]);
//   const BakeLightSample sample =
//       SampleBakeLight(emitter, point.position, random.y, random.z, BakeLightUse::Direct);
struct BakeLightEmitter {
    const BakeLight* light = nullptr;
    // BakeLightUse 순서의 색이다(색 × 밝기, rect는 넓이로 나눈 값).
    Vec3 colors[2];
    Vec3d position;
    // 빛이 나가는 방향과 광원 +Z, 둘의 외적이다(모두 단위 벡터).
    Vec3d normal;
    Vec3d tangent;
    Vec3d bitangent;
    double inverseRadius = 0.0;
    // Spot: 바깥 각의 cos과 1 / (안쪽 cos − 바깥 cos)이다. 두 각이 같으면 배율이 0이다.
    double cosOuterCone = -1.0;
    double inverseConeRange = 0.0;
    // Directional: sin²(각도 / 2)다.
    double sinSquared = 0.0;
    // Rect: barn door 각의 cos이다.
    double cosBarnDoor = 0.0;
};

ROCKS_IGNISCORE_API BakeLightEmitter MakeBakeLightEmitter(const BakeLight& light) noexcept;

// 광원 고르기의 가중이다(0 이상). 표면 법선은 보지 않는다. 0이면 이 점에 빛이 닿지 않는다.
ROCKS_IGNISCORE_API float EstimateBakeLight(const BakeLightEmitter& emitter, const Vec3& point,
                                            BakeLightUse use) noexcept;

// 광원 위 한 점을 고른다. u·v는 [0, 1)이다.
ROCKS_IGNISCORE_API BakeLightSample SampleBakeLight(const BakeLightEmitter& emitter,
                                                    const Vec3& point, float u, float v,
                                                    BakeLightUse use) noexcept;

// 단위 벡터 direction 쪽에 이 광원이 있는지와 그 휘도다.
ROCKS_IGNISCORE_API BakeLightHit EvaluateBakeLight(const BakeLightEmitter& emitter,
                                                   const Vec3& point, const Vec3& direction,
                                                   BakeLightUse use) noexcept;

} // namespace rocks::ignis
