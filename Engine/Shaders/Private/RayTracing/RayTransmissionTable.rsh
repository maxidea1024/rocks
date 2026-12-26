// 반투명 구획의 투과 테이블이다(Docs/Design/RayScene 10.13.4절). C++ Renderer/RayOpacityTable.h와 같은 배치다. 작은 삼각형의
// 번호는 불투명도 테이블의 것(RayOpacityBitOf)을 쓴다. 구획 기록의 level은 한 변을 나눈 지수 + 1이다.
//
// 사용 예:
//   const uint2 packed = PackRayTransmission(color);        // 평가하는 CS
//   const float3 color = UnpackRayTransmission(packed);     // 그림자 광선
#pragma once

#include "/Engine/Private/Math/BitPacking.rsh"
#include "/Engine/Shared/RaySceneLayout.h"

// 어두운 색의 단계를 촘촘히 두려고 제곱근을 담는다. 둘째 word는 아직 0이다.
uint2 PackRayTransmission(float3 transmission) {
    return uint2(PackRGB10A2Unorm(float4(sqrt(saturate(transmission)), 0.0)), 0u);
}

float3 UnpackRayTransmission(uint2 packed) {
    const float3 root = UnpackRGB10A2Unorm(packed.x).xyz;
    return root * root;
}

// 테이블의 첫 word에서 잰, 삼각형 primitive의 작은 삼각형 cell의 word다. subdivision은 level − 1이다.
uint RayTransmissionWordOf(uint primitive, uint cell, uint subdivision) {
    return ((primitive << (2u * subdivision)) + cell) * RayTransmissionWords;
}
