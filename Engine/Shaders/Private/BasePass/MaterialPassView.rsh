// 머티리얼이 읽는 view의 값 가운데 그림자 pass에서 그리기마다 하나가 아닌 것이다(Docs/Design/VirtualShadows 5.6절). 머티리얼
// pass의 공급 함수와 정점 입력은 View 상수 대신 이 이름을 읽는다.
//
// 보통은 View 상수의 다른 이름일 뿐이다. MATERIAL_PASS_VIEW_VARIES가 1인 pass는 처음 값이 View 상수인 static 변수로 읽고,
// 머티리얼을 계산하기 전에 바꿀 수 있다. 가상 그림자의 풀에서는 그리기 하나에 맵 여럿이 섞이기 때문이다.
//
// 사용 예(그림자 pass의 원문):
//   #define MATERIAL_PASS_VIEW_VARIES 1
//   #include "/Engine/Private/BasePass/MeshPassCommon.rsh"
//   ...
//   MaterialPassRenderSize = mapTexels;   // 진입 함수의 첫머리
#pragma once

#include "/Engine/Generated/RendererShaders/ViewConstants.rsh"

#ifndef MATERIAL_PASS_VIEW_VARIES
#define MATERIAL_PASS_VIEW_VARIES 0
#endif

#if MATERIAL_PASS_VIEW_VARIES
static float4x4 MaterialPassTranslatedWorldToView = translatedWorldToView;
static float4x4 MaterialPassViewToTranslatedWorld = viewToTranslatedWorld;
static float2 MaterialPassRenderSize = renderSize;
static float2 MaterialPassInvRenderSize = invRenderSize;
static float2 MaterialPassViewRectMin = viewRectMin;
// WPO를 끄는 거리와 견줄 값(cm²)이다. 0이면 카메라까지의 거리로 끈다(GpuSceneEvaluatesWorldOffset).
static float MaterialPassWorldOffsetRange = 0.0;
#else
#define MaterialPassTranslatedWorldToView translatedWorldToView
#define MaterialPassViewToTranslatedWorld viewToTranslatedWorld
#define MaterialPassRenderSize renderSize
#define MaterialPassInvRenderSize invRenderSize
#define MaterialPassViewRectMin viewRectMin
#define MaterialPassWorldOffsetRange 0.0
#endif

// view가 보는 방향(카메라 상대 world)이다.
float3 MaterialPassViewForward() {
    return float3(MaterialPassTranslatedWorldToView[0].z, MaterialPassTranslatedWorldToView[1].z,
                  MaterialPassTranslatedWorldToView[2].z);
}
