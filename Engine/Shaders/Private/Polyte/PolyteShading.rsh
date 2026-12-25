// Polyte 셰이딩 준비 pass들이 함께 쓰는 자원과 함수다(Docs/Design/Polyte 6.2.2절, 배치는 Shared/PolyteShadingLayout.h).
// 파라미터 묶음은 PolyteShadingParameters다.
//
// root 상수 PolyteShading: polyteShadingRect = (장면 버퍼 안 view 사각형의 시작 xy, 크기 zw), polyteShadingBins.x = bin
// 번호의 끝이다.
#pragma once

#include "/Engine/Private/Common/ShaderPrelude.rsh"
#include "/Engine/Generated/RendererShaders/PolyteShadingConstants.rsh"
#include "/Engine/Generated/RendererShaders/PolyteShadingParameters.rsh"
#include "/Engine/Private/Polyte/PolyteMaterialBin.rsh"

// view 사각형 안의 픽셀이 셰이딩할 bin이다. 0이면 셰이딩하지 않는다.
uint LoadPolyteShadingBin(uint2 place) {
    return PolyteBinFromMaterialDepth(
        polyteMaterialDepth.Load(int3(PolyteShading.polyteShadingRect.xy + place, 0)));
}
