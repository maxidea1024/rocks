// 맞은 표면이 한 프레임에 움직인 거리다(Docs/Design/RayScene 5.2절 — UE GetWorldVelocity의 인스턴스 쪽).
//
// include하기 전에 파라미터 묶음이 Buffer<float4> gpuSceneInstances(GPU Scene 항목)를 선언하고 View 공유 상수가 있어야
// 한다.
//
// 사용 예:
//   const RaySceneHit hit = TraceRayScene(ray, RAY_FLAG_NONE, RayMaskOpaque);
//   const float motion = hit.found ? length(RaySceneMotion(hit.sceneRow, hit.localPosition)) : 0.0;
#pragma once

#include "/Engine/Generated/RendererShaders/ViewConstants.rsh"
#include "/Engine/Shared/GpuSceneLayout.h"

// first는 행렬의 첫 열의 자리다.
float3 RaySceneRelativePosition(uint first, float4 localPosition) {
    return float3(dot(localPosition, gpuSceneInstances[first]), dot(localPosition, gpuSceneInstances[first + 1u]),
                  dot(localPosition, gpuSceneInstances[first + 2u]));
}

// 인스턴스의 변환만 본다. 지난 프레임의 자리에서 이번 자리로 가는 world 벡터(cm)이고, 카메라의 움직임은 들어 있지
// 않다. 멈춘 인스턴스는 정확히 0이다.
float3 RaySceneMotion(uint sceneRow, float3 localPosition) {
    const uint base = sceneRow * GpuSceneInstanceFloat4Count;
    const float4 local = float4(localPosition, 1.0);
    precise const float3 current = RaySceneRelativePosition(base + GpuSceneCurrentMatrixFloat4, local);
    precise const float3 previous = RaySceneRelativePosition(base + GpuScenePreviousMatrixFloat4, local);
    precise const float3 high = gpuSceneInstances[base + GpuSceneCurrentPositionFloat4].xyz -
                                gpuSceneInstances[base + GpuScenePreviousPositionFloat4].xyz;
    return high + (current - previous);
}
