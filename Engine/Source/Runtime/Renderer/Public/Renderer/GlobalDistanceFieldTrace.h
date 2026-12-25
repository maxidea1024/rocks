#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>
#include <Renderer/GlobalDistanceFieldSampling.h>
#include <Renderer/GlobalDistanceFieldSettings.h>

// 전역 거리장을 따라가는 광선 추적의 CPU 짝이다(Docs/Design/Renderer 37.5d절 —
// DistanceField/GlobalDistanceFieldTrace.rsh와 같은 식을 double로 계산한다).
//
// 사용 예:
//   GlobalDistanceFieldRay ray;
//   ray.start = position;
//   ray.direction = direction;                 // 단위 벡터
//   ray.maxDistance = 10000.0;
//   const GlobalDistanceFieldHit hit = TraceGlobalDistanceField(field, settings, ray);
namespace rocks::render {

struct GlobalDistanceFieldRay {
    Vec3d start;
    Vec3d direction{1.0, 0.0, 0.0};
    double minDistance = 0.0;
    double maxDistance = 0.0;
    // 거리에 곱해 나아가는 배율과, 최소 걸음(voxel 반 개 대비)이다.
    double stepScale = 1.0;
    double minStepScale = 1.0;
    // 표면을 넓히는 양이 참이면 광선 거리, 거짓이면 지금까지 가장 멀었던 표면 거리에 비례한다.
    bool expandsByRayDistance = true;
    double initialSurfaceDistance = 0.0;
    // 시작과 끝을 당기는 양(voxel 반 개 대비)이다.
    double startBias = 0.0;
    double endBias = 0.0;
    // coverage가 낮은 곳을 잡음으로 통과시킨다. 잡음 자리는 픽셀 중심이고 프레임은 mod 8이다.
    bool ditheredTransparency = false;
    float noiseX = 0.0f;
    float noiseY = 0.0f;
    uint32 noiseFrame = 0;
};

struct GlobalDistanceFieldHit {
    bool found = false;
    // 시작에서 맞은 자리까지의 거리(cm)다. 맞지 않으면 최대 거리다.
    double distance = 0.0;
    uint32 clipmap = 0;
    uint32 steps = 0;
    // 맞은 자리에서 표면을 넓힌 양(cm)이다.
    double expanded = 0.0;
};

// settings는 넓힘·최소 걸음·흐린 투명의 값만 쓴다.
ROCKS_RENDERER_API GlobalDistanceFieldHit TraceGlobalDistanceField(
    const GlobalDistanceFieldData& field, const GlobalDistanceFieldSettings& settings,
    const GlobalDistanceFieldRay& ray) noexcept;

} // namespace rocks::render
