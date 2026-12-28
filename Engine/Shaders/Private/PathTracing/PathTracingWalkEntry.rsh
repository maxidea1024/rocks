// 표면 아래로 들어간 경로가 다음 추적까지 들고 있는 매질이다(Docs/Design/RayScene 12.5.1절, 배치는 Shared/RaySceneLayout.h).
// 들어간 자리(면 위의 점)와 바깥을 보는 셰이딩 법선은 RayPath의 start와 direction에 있다. 면 법선과 거리는 들어간 히트의 기록에
// 그대로 남아 있다. 걷는 경로는 alive와 background가 함께 참이다.
//
// 사용 예:
//   if (IsWalkingRayPath(path)) { const PathWalkState state = LoadPathWalkState(rayPathsOutput, address); ... }
#pragma once

#include "/Engine/Private/Math/BitPacking.rsh"
#include "/Engine/Private/RayTracing/RayPath.rsh"
#include "/Engine/Private/RayTracing/RaySurface.rsh"
#include "/Engine/Shared/RaySceneLayout.h"

// 면에서 떠나는 광선의 시작을 띄우는 거리의 하한(cm)과, 좌표의 크기에 곱하는 값(float의 16 ulp)이다. 광선이 그 면을 다시 맞지
// 않게 할 뿐이고, 걸은 자리에는 넣지 않는다. 넣으면 평균 자유 경로가 짧은 매질이 그만큼 어두워진다(12.5.2절).
static const float PathWalkBias = 0.00390625;
static const float PathWalkRelativeBias = 1.9073486328125e-6;

float PathWalkBiasAt(float3 position, float distanceAlong) {
    const float3 size = abs(position);
    return max(max(max(size.x, size.y), max(size.z, distanceAlong)) * PathWalkRelativeBias, PathWalkBias);
}

struct PathWalkState {
    float3 color;
    // 평균 자유 경로(cm)다.
    float3 radius;
    float phaseG;
    // 들어간 면이 앞면이다.
    bool frontFace;
};

bool IsWalkingRayPath(RayPath path) {
    return path.alive && path.background;
}

void StorePathWalkState(RWByteAddressBuffer output, uint address, PathWalkState state) {
    // half의 최댓값이다.
    const float3 radius = min(state.radius, 65504.0);
    output.Store4(address, uint4(PackRaySurfaceColor(state.color), PackHalf2(radius.xy),
                                 PackHalf2(float2(radius.z, state.phaseG)), state.frontFace ? 1u : 0u));
}

PathWalkState LoadPathWalkState(RWByteAddressBuffer source, uint address) {
    const uint4 words = source.Load4(address);
    const float2 last = UnpackHalf2(words.z);
    PathWalkState state;
    state.color = UnpackRaySurfaceColor(words.x);
    state.radius = float3(UnpackHalf2(words.y), last.x);
    state.phaseG = last.y;
    state.frontFace = words.w != 0u;
    return state;
}
