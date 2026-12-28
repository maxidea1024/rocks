// 머티리얼 pass의 픽셀 셰이더가 런타임 가상 텍스처를 읽을 준비를 하고 피드백을 적는 함수다(Docs/Design/VirtualTexture
// 7.8절 — UE FinalizeVirtualTextureFeedback). View 상수와 Material/MaterialCommon.rsh 뒤에 include한다. 가상 텍스처를
// 읽지 않는 머티리얼에서는 모두 비어 있다.
//
// 피드백을 적는 pass는 머티리얼 원문보다 먼저 정의한다:
// - MATERIAL_PASS_VIRTUAL_TEXTURE_FEEDBACK: 1 = 불투명 칸에 적는다, 2 = 덧그리는 칸에 적는다(물, 데칼, 투명).
// - MATERIAL_PASS_NEEDS_LATE_DEPTH: 이른 깊이 시험을 켤 수 없는 조건이다. 픽셀 셰이더가 깊이를 내거나, 버린 픽셀이
//   깊이를 남기면 안 될 때다. 정의하지 않으면 늘 켤 수 있다.
// - MATERIAL_PASS_FEEDBACK_WHOLE_TARGET: 대상 전체가 view 하나의 자리를 나눈다. view 사각형마다 View 상수가 다른 pass가
//   정의한다(Radia 카드의 캡처 atlas).
// 화면의 View 상수로 다른 카메라를 그리는 pass(그림자, voxel화)는 MATERIAL_PASS_BLENDS_VIRTUAL_TEXTURE_LEVELS를 정의한다.
// 셰이더 타입은 permutation VIRTUAL_TEXTURE_FEEDBACK을 가진다(RendererShaderTypes.cpp).
//
// 사용 예:
//   MATERIAL_PASS_FEEDBACK_DEPTH_TEST
//   void PassPixel(VertexInputVaryings varyings, ...) {
//       MaterialInputs inputs = MeshPassMaterialPixelInputs(varyings, isFrontFace);  // Begin을 부른다
//       ... // 버림과 머티리얼 계산
//       WriteMaterialVirtualTextureFeedback(VertexInputGetInstanceIndex(varyings));
//   }
#pragma once

#include "/Engine/Generated/RendererShaders/ViewConstants.rsh"
#include "/Engine/Private/Math/ScreenNoise.rsh"
#include "/Engine/Private/VirtualTexture/VirtualTextureViewMode.rsh"
#include "/Engine/Shared/ViewFlagDefinitions.h"

#if MATERIAL_USES_VIRTUAL_TEXTURE && VIRTUAL_TEXTURE_FEEDBACK && MATERIAL_PASS_VIRTUAL_TEXTURE_FEEDBACK
#define MATERIAL_WRITES_VIRTUAL_TEXTURE_FEEDBACK 1
#else
#define MATERIAL_WRITES_VIRTUAL_TEXTURE_FEEDBACK 0
#endif

#if MATERIAL_WRITES_VIRTUAL_TEXTURE_FEEDBACK
#include "/Engine/Generated/RendererShaders/VirtualTextureFeedbackConstants.rsh"
#if ROCKS_BACKEND_D3D11
// Direct3D 11은 색 대상과 픽셀 단계의 저장 이미지가 번호를 나눠 쓴다. 컴파일러는 이 셰이더가 적는 대상의 바로 뒤를 주므로,
// 적지 않는 대상까지 묶인 pass(GBuffer D)에서는 겹쳐서 그리기가 버려진다. 색 대상이 쓰지 않는 마지막 번호에 둔다.
ROCKS_IMAGE_FORMAT(r32ui) RWTexture2D<uint> VirtualTextureFeedbackBoard : register(u7);
#else
ROCKS_IMAGE_FORMAT(r32ui) RWTexture2D<uint> VirtualTextureFeedbackBoard;
#endif
#endif

// 저장 이미지 쓰기는 깊이 시험에 떨어질 픽셀도 한다. 시험을 앞당겨 보이는 픽셀만 적는다.
#if MATERIAL_WRITES_VIRTUAL_TEXTURE_FEEDBACK && !MATERIAL_PASS_NEEDS_LATE_DEPTH
#define MATERIAL_PASS_FEEDBACK_DEPTH_TEST [earlydepthstencil]
#else
#define MATERIAL_PASS_FEEDBACK_DEPTH_TEST
#endif

// 머티리얼을 계산하기 전에 부른다. svPosition은 SV_Position의 xy다.
void BeginMaterialVirtualTexture(float2 svPosition) {
#if MATERIAL_USES_VIRTUAL_TEXTURE
    materialVirtualTextureState = (MaterialVirtualTextureState)0;
    // 깊이만 그리는 pass도 같은 noise를 쓴다. level이 다르면 opacity mask가 pass마다 달라져 구멍이 난다.
#if !MATERIAL_PASS_BLENDS_VIRTUAL_TEXTURE_LEVELS
    materialVirtualTextureState.usesNoise = (viewFlags & VIEW_FLAG_VIRTUAL_TEXTURE_NOISE) != 0u;
    materialVirtualTextureState.noise = InterleavedGradientNoise(svPosition, frameIndexMod8);
    materialVirtualTextureState.showsReads = IsVirtualTextureViewMode();
#endif
#if MATERIAL_WRITES_VIRTUAL_TEXTURE_FEEDBACK
    materialVirtualTextureState.feedback =
        MakeVirtualTextureFeedback(virtualTextureFeedbackSelection, virtualTextureFeedbackPlace);
#if MATERIAL_PASS_FEEDBACK_WHOLE_TARGET
    materialVirtualTextureState.pixel = uint2(svPosition);
#else
    materialVirtualTextureState.pixel = uint2(svPosition - viewRectMin);
#endif
    materialVirtualTextureState.writesFeedback =
        VirtualTextureFeedbackSelects(materialVirtualTextureState.feedback, materialVirtualTextureState.pixel);
#endif
#endif
}

// 머티리얼을 모두 계산하고 버릴 픽셀을 버린 뒤에 한 번 부른다. overlayKey는 겹쳐 그리는 물체마다 다른 값이다. 불투명
// 칸에 적는 pass에서는 쓰지 않는다.
void WriteMaterialVirtualTextureFeedback(uint overlayKey) {
#if MATERIAL_WRITES_VIRTUAL_TEXTURE_FEEDBACK
    if (materialVirtualTextureState.requestCount == 0u) {
        return;
    }

    const VirtualTextureFeedback feedback = materialVirtualTextureState.feedback;
#if MATERIAL_PASS_VIRTUAL_TEXTURE_FEEDBACK == 1 && !MATERIAL_PASS_NEEDS_LATE_DEPTH
    const uint column = VirtualTextureFeedbackOpaqueColumn;
#else
    // 가려진 픽셀도 적는 것은 보이는 면의 칸을 덮지 않게 덧그리는 칸에 적는다.
    const uint column = VirtualTextureFeedbackOverlayColumn(feedback, overlayKey);
#endif
    VirtualTextureFeedbackBoard[VirtualTextureFeedbackCell(feedback, materialVirtualTextureState.pixel, column)] =
        materialVirtualTextureState.request;
#endif
}
