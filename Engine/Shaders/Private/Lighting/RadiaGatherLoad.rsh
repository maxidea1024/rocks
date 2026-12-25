// Radia view의 화면 간접광 텍스처를 읽는다(Docs/Design/Renderer 37.5m절 6·37.5o절 4). forwardLight 자원(ForwardLightResources —
// Forward+ base pass·Deferred 조명 파라미터)과 View 상수를 가진 셰이더가 넣는다.
//
// 텍스처(forwardLight.indirectIrradiance)는 view 사각형 크기의 칸을 위에서부터 앞면, 양면 잎의 뒷면, 거친 반사(Deferred만),
// 짧은 거리 AO(37.5n절 7 — 끄면 이 칸이 없다)로 가진다. 앞의 둘은 조도 ÷ π, 거친 반사는 밝기이고 모두 노출을 뺀 값이다.
// 구하지 못한 view는 검은 1×1이다.
#pragma once

#include "/Engine/Shared/RadiaProbeLayout.h"
#include "/Engine/Shared/ViewFlagDefinitions.h"

// 1이면 거친 반사의 칸이 있다. Deferred 조명 pass가 1로 정의한다.
#ifndef SKY_LIGHTING_SPECULAR_FROM_SCREEN
#define SKY_LIGHTING_SPECULAR_FROM_SCREEN 0
#endif

bool ScreenIndirectFromRadia() {
    return (viewFlags & VIEW_FLAG_RADIA_GATHER) != 0u;
}

// 한 칸의 값이다. 후처리의 간접광 배율을 곱한다. 구하지 못한 view는 검정이다.
float3 LoadRadiaGatherRow(float4 svPosition, uint row) {
    uint width = 0u;
    uint height = 0u;
    forwardLight_indirectIrradiance.GetDimensions(width, height);
    const int2 last = int2(int(width), int(height)) - 1;
    const int2 pixel = min(int2(svPosition.xy - viewRectMin) + int2(0, int(row) * int(renderSize.y)), last);
    return forwardLight_indirectIrradiance.Load(int3(pixel, 0)).rgb * indirectLightingColorScale.rgb;
}

// 짧은 거리 AO다: rgb는 열린 쪽의 방향(world) × 열린 비율, a는 세기(0이면 쓰지 않는다)다. Radia view에서만 부른다.
float4 LoadRadiaGatherOcclusion(float4 svPosition) {
#if SKY_LIGHTING_SPECULAR_FROM_SCREEN
    const int row = int(RadiaGatherRoughRow) + 1;
#else
    const int row = int(RadiaGatherRoughRow);
#endif
    uint width = 0u;
    uint height = 0u;
    forwardLight_indirectIrradiance.GetDimensions(width, height);
    const int rows = int(renderSize.y);
    const int2 pixel = int2(svPosition.xy - viewRectMin);
    float4 occlusion = float4(0.0, 0.0, 1.0, 0.0);
    if (int(height) >= rows * (row + 1)) {
        occlusion = forwardLight_indirectIrradiance.Load(int3(pixel + int2(0, rows * row), 0));
    }

    return occlusion;
}
