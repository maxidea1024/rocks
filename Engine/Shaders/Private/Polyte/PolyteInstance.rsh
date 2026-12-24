// 보이는 cluster와 그 인스턴스를 읽는 함수다(Docs/Design/Polyte 5.4.2절과 6.3절). polyteScene, polyteSections,
// polyteVisibleRead를 선언하는 파라미터 묶음을 먼저 include한다.
#pragma once

#include "/Engine/Private/Common/ShaderPrelude.rsh"
#include "/Engine/Shared/GpuSceneLayout.h"
#include "/Engine/Shared/PolyteCullLayout.h"
#include "/Engine/Shared/PolyteVisibilityLayout.h"

// 보이는 cluster 하나다.
struct PolyteDrawCluster {
    // GPU Scene 행, culling 후보의 플래그, view 번호다.
    uint row;
    uint flags;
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
    result.flags = words.x & ~PolyteRowMask;
    result.place = words.y;
    result.view = words.z & PolyteItemViewMask;
    return result;
}

// position과 columns는 GPU Scene 항목 안에서 변환이 있는 자리다. 현재 변환이면
// GpuSceneCurrentPositionFloat4·GpuSceneCurrentMatrixFloat4, 이전 변환이면 GpuScenePrevious...다.
PolyteTransform MakePolyteTransform(uint row, uint position, uint columns, float3 cameraHigh, float3 cameraLow,
                                    float4x4 toClip) {
    const uint scene = row * GpuSceneInstanceFloat4Count;
    PolyteTransform transform;
    transform.offsetHigh = polyteScene[scene + position].xyz - cameraHigh;
    transform.cameraLow = cameraLow;
    transform.column0 = polyteScene[scene + columns];
    transform.column1 = polyteScene[scene + columns + 1u];
    transform.column2 = polyteScene[scene + columns + 2u];
    transform.toClip = toClip;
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
