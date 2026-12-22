// 피사계 심도(DOF) CS가 같이 쓰는 상수와 축소 식이다(Docs/Design/Renderer 51.5.5절 PP2a1 — UE DiaphragmDOF
// DOFCommon.ush·DOFDownsample.ush). CoC 반경은 음수가 전경, 양수가 배경이다. half 이하 텍스처는 사각형 원점이 (0, 0)이고
// 크기가 사각형 크기다. CPU 짝은 Renderer/PostDepthOfField.h와 Sandbox DepthOfFieldSelfTest다.
#pragma once

// 닿지 않는 CoC 반경의 표지 값(DepthOfFieldUnreachableRadius)과 타일 한 변(DepthOfFieldTileSize)이다.
static const float DepthOfFieldUnreachable = 16384.0;
static const int DepthOfFieldTileSide = 8;
// 조리개 모양 LUT 한 변(C++ DepthOfFieldBokehLutSize)이다.
static const int DepthOfFieldBokehLutSide = 32;

// 2 × 2의 index번째 자리다: (0, 0)·(1, 0)·(0, 1)·(1, 1). 모든 축소가 이 순서로 읽는다.
int2 DepthOfFieldSquare(uint index) {
    return int2(int(index & 1u), int(index >> 1));
}

// 넷의 CoC를 하나로 줄인다(UE DOWNSAMPLE_COC_OPERATOR 2 — 표본 순서에 따라 다르다). 전경 표본이 있으면 전경을 남기고,
// 배경끼리는 작은 쪽을 남겨 얇은 물체가 사라지지 않는다.
float DepthOfFieldReduceCoc(float4 coc) {
    float reduced = coc.x;
    reduced = abs(reduced) > coc.y ? coc.y : reduced;
    reduced = abs(reduced) > coc.z ? coc.z : reduced;
    reduced = abs(reduced) > coc.w ? coc.w : reduced;
    return reduced;
}

// 줄인 CoC보다 가까운(작은) 표본의 색을 버리는 가중이다. 줄인 값이 넷 가운데 하나라 가중 합은 1 이상이다.
float4 DepthOfFieldBilateralWeights(float reduced, float4 coc, float multiplier) {
    return saturate(1.0 - (reduced - coc) * (64.0 * multiplier));
}
