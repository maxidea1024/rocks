// GPU Scene 항목의 변환으로 local 자리를 clip으로 옮긴다(Docs/Design/Polyte 5.4.2절). polyteScene을 선언하는 파라미터
// 묶음을 먼저 include한다.
#pragma once

#include "/Engine/Private/Common/ShaderPrelude.rsh"
#include "/Engine/Shared/GpuSceneLayout.h"

// local → translated world → clip이다. 큰 좌표는 상위끼리 먼저 뺀다(GpuSceneRead.rsh와 같은 식).
struct PolyteTransform {
    float3 offsetHigh;
    float3 cameraLow;
    float4 column0;
    float4 column1;
    float4 column2;
    float4x4 toClip;
};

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

float3 PolyteTranslatedPosition(PolyteTransform transform, float3 local) {
    precise const float4 homogeneous = float4(local, 1.0);
    precise const float3 relative =
        float3(dot(homogeneous, transform.column0), dot(homogeneous, transform.column1),
               dot(homogeneous, transform.column2));
    precise const float3 translated = transform.offsetHigh + (relative - transform.cameraLow);
    return translated;
}

float4 PolyteClipPosition(PolyteTransform transform, float3 local) {
    precise const float3 translated = PolyteTranslatedPosition(transform, local);
    precise const float4 clip = mul(float4(translated, 1.0), transform.toClip);
    return clip;
}
