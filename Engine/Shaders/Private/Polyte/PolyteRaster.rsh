// Polyte 래스터 셰이더들이 함께 쓰는 자원과 함수다(Docs/Design/Polyte 5.5절, UE NaniteRasterizationCommon.ush).
// 파라미터 묶음은 PolyteRasterParameters다. 소프트웨어와 하드웨어가 같은 정점에서 같은 clip 값을 얻어야 틈이 없으므로
// 정점 계산은 여기 하나이고 모두 precise다.
//
// root 상수 PolyteRaster: polyteRasterSize = (view 픽셀 크기 xy, 보이는 목록의 용량, 0)이다.
#pragma once

#include "/Engine/Private/Common/ShaderPrelude.rsh"
#include "/Engine/Private/Polyte/PolytePage.rsh"
#include "/Engine/Private/Polyte/PolyteVisibility.rsh"
#include "/Engine/Shared/GpuSceneLayout.h"
#include "/Engine/Shared/PolyteCullLayout.h"
#include "/Engine/Generated/RendererShaders/PolyteRasterConstants.rsh"
#include "/Engine/Generated/RendererShaders/PolyteRasterParameters.rsh"

// 보이는 cluster 하나다.
struct PolyteDrawCluster {
    // GPU Scene 행과 view 번호다.
    uint row;
    uint view;
    uint place;
};

// local → translated world → clip이다. 큰 좌표는 상위끼리 먼저 뺀다(GpuSceneRead.rsh와 같은 식).
struct PolyteTransform {
    float3 offsetHigh;
    float3 cameraLow;
    float4 column0;
    float4 column1;
    float4 column2;
    float4x4 toClip;
};

// place는 목록의 자리(0부터)다.
PolyteDrawCluster LoadPolyteDrawCluster(uint place) {
    const uint3 words = polyteVisibleRead.Load3(place * (PolyteItemWords * 4u));
    PolyteDrawCluster result;
    result.row = words.x & PolyteRowMask;
    result.place = words.y;
    result.view = words.z & PolyteItemViewMask;
    return result;
}

PolyteTransform LoadPolyteTransform(PolyteDrawCluster cluster) {
    const uint scene = cluster.row * GpuSceneInstanceFloat4Count;
    const uint view = cluster.view * PolyteViewFloat4Count;
    const uint clip = view + PolyteViewClip;
    PolyteTransform transform;
    transform.offsetHigh =
        polyteScene[scene + GpuSceneCurrentPositionFloat4].xyz - polyteViews[view + PolyteViewCameraHigh].xyz;
    transform.cameraLow = polyteViews[view + PolyteViewCameraLow].xyz;
    transform.column0 = polyteScene[scene + GpuSceneCurrentMatrixFloat4];
    transform.column1 = polyteScene[scene + GpuSceneCurrentMatrixFloat4 + 1u];
    transform.column2 = polyteScene[scene + GpuSceneCurrentMatrixFloat4 + 2u];
    transform.toClip =
        float4x4(polyteViews[clip], polyteViews[clip + 1u], polyteViews[clip + 2u], polyteViews[clip + 3u]);
    return transform;
}

float4 PolyteClipPosition(PolyteTransform transform, float3 local) {
    precise const float4 homogeneous = float4(local, 1.0);
    precise const float3 relative =
        float3(dot(homogeneous, transform.column0), dot(homogeneous, transform.column1),
               dot(homogeneous, transform.column2));
    precise const float3 translated = transform.offsetHigh + (relative - transform.cameraLow);
    precise const float4 clip = mul(float4(translated, 1.0), transform.toClip);
    return clip;
}

// 음수 배율이라 앞면이 도는 방향이 반대다.
bool PolyteIsFlipped(uint row) {
    const uint flags = (uint)polyteScene[row * GpuSceneInstanceFloat4Count + GpuSceneCurrentPositionFloat4].w;
    return (flags & GpuSceneInstanceFlagNegativeDeterminant) != 0u;
}

// 섹션 하나의 상태 bit다. 표가 없으면 0이다.
uint PolyteSectionState(uint row, uint section) {
    const uint start = (uint)polyteScene[row * GpuSceneInstanceFloat4Count + GpuSceneWorldOffsetFloat4].w;
    return start != 0u ? polyteSections[start - 1u + section] : 0u;
}
