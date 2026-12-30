// 편집 보기 모드 Wireframe 색이다(Docs/Design/Renderer 42.5c절 RN6c). 인스턴스 색(GPU Scene actor w
// — sRGB 8bit)을 선형으로 풀고 UE 기본 세기 0.5^2.2를 곱한다(UE ApplySelectionIntensity — 선택·hover가
// 아닐 때, PrimitiveDrawingUtils.cpp:1531–1546). GpuSceneRead.rsh 뒤에 include한다.
#pragma once

#include "/Engine/Private/Color/TransferFunctions.rsh"

// 선택·hover가 아닌 Wireframe 세기다(UE BaseIntensity 0.5를 2.2 제곱한 0.5^2.2 — 상수식 대신 값을 둔다:
// GLSL 변환이 전역 상수 초기화의 함수 호출을 받지 않을 수 있다).
static const float WireframeBaseIntensity = 0.21763764;

float3 WireframeLinearColor(uint instanceIndex) {
    return SrgbToLinear(GpuSceneWireframeColorSrgb(instanceIndex)) * WireframeBaseIntensity;
}
