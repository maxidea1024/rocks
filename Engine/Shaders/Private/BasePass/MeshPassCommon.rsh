// 머티리얼 메시 pass 공통 틀이다(Docs/Design/Renderer 21.3·21.6·21.9절, 엔진 셰이더 A07). 머티리얼
// pass 엔트리 원문(.rsf)이 RENDER_PATH_DEFERRED·RENDER_PATH_FORWARD_PLUS를 정의한 뒤 include한다.
// 공급 기능 VIEW·VERTEX·PRIMITIVE를 정의하고 머티리얼 문맥(MaterialContext) → 공급 함수
// (MaterialPassSupply) → 머티리얼 공통·생성 원문(MaterialCommon) → 정점 입력 순으로 include한다(공급
// 함수가 생성 원문보다 먼저 선언돼야 한다).
//
// 정점: 정점 입력 중간값 → EvaluateMaterialVertex → (WPO를 더한) 카메라 상대 위치 → clip. 위치는
// GpuSceneTranslatedWorldPosition 하나로 만들고 SV_Position은 precise다(21.3절 위치 불변 — depth·base
// pass의 Equal 깊이).
// 픽셀: 문맥 구조체 → EvaluateMaterialNormal(→ pixelNormal·reflectionVector) → pass 함수.
#pragma once

#define MATERIAL_SUPPLY_VIEW 1
#define MATERIAL_SUPPLY_VERTEX 1
#define MATERIAL_SUPPLY_PRIMITIVE 1

#include "/Engine/Private/Material/MaterialContext.rsh"
#include "/Engine/Private/BasePass/MaterialPassSupply.rsh"
#include "/Engine/Private/Material/MaterialCommon.rsh"

#define VERTEX_INPUT_POSITION_ONLY 0
#define VERTEX_INPUT_MATERIAL_PASS 1
#include "/Engine/Generated/VertexInput.rsh"

// 머티리얼 정점 함수(WPO)를 거친 카메라 상대 위치다. 모든 머티리얼 VS가 이 함수 하나로 위치를 만든다
// (21.3절 위치 불변 — depth·base pass의 Equal 깊이).
float3 MeshPassMaterialTranslatedPosition(VertexInputAttributes input, VertexInputIntermediates intermediates,
                                          out MaterialVertexResult result) {
    const MaterialVertexInputs inputs = VertexInputGetMaterialVertexInputs(input, intermediates);
    result = (MaterialVertexResult)0;
    EvaluateMaterialVertex(inputs, result);
#if MATERIAL_USES_WPO
    precise const float3 translated = intermediates.translatedWorldPosition + result.worldPositionOffset;
#else
    precise const float3 translated = intermediates.translatedWorldPosition;
#endif
    return translated;
}

// 머티리얼 VS의 픽셀 입력 전체다.
VertexInputVaryings MeshPassMaterialVertex(VertexInputAttributes input, uint instanceId) {
    const VertexInputIntermediates intermediates = VertexInputGetIntermediates(input, instanceId);
    MaterialVertexResult result;
    const float3 translated = MeshPassMaterialTranslatedPosition(input, intermediates, result);
    return VertexInputGetVaryings(input, intermediates, result, translated, GpuSceneClipPosition(translated));
}

// 머티리얼 VS의 clip 위치만이다(픽셀 셰이더가 머티리얼 값을 읽지 않는 depth — UE TDepthOnlyVS의 위치 전용 출력).
float4 MeshPassMaterialClipPosition(VertexInputAttributes input, uint instanceId) {
    const VertexInputIntermediates intermediates = VertexInputGetIntermediates(input, instanceId);
    MaterialVertexResult result;
    return GpuSceneClipPosition(MeshPassMaterialTranslatedPosition(input, intermediates, result));
}

// 픽셀 문맥 구조체(노멀·반사 벡터까지)다.
MaterialInputs MeshPassMaterialPixelInputs(VertexInputVaryings varyings, bool isFrontFace) {
    MaterialInputs inputs = VertexInputGetMaterialInputs(varyings, isFrontFace);
    VertexInputFinishMaterialInputs(inputs);
    return inputs;
}

// 마스크 머티리얼의 버림이다(UE clip(OpacityMask − ClipValue) — DepthOnlyPixelShader.usf·
// BasePassPixelShader.usf). 마스크가 아니면 아무것도 하지 않는다.
void MeshPassClipMask(MaterialInputs inputs) {
#if MATERIAL_USES_OPACITY_MASK
    clip(EvaluateMaterialOpacityMask(inputs) - MATERIAL_OPACITY_MASK_CLIP);
#endif
}

// PDO를 더한 장치 깊이다(UE ApplyPixelDepthOffsetToMaterialParameters — MaterialTemplate.ush:4839–4900).
// 카메라에서 멀어지는 쪽으로만 민다(원래 깊이로 clamp). prepass와 base pass가 같은 함수를 써야 Equal
// 깊이가 맞는다(14.1절). 방향 모드는 생성 원문 정의 MATERIAL_PIXEL_DEPTH_OFFSET_LEGACY(MSR24)를 따르고,
// 정의가 오기 전에는 머티리얼 기본값(AlongCameraVector — MaterialTraitsDesc)이다(21.9절).
// 셰이딩 위치를 PDO로 옮기는 UE 갱신은 조명이 생기는 RS1에서 더한다(RS0 Unlit는 위치로 조명하지 않는다).
#if MATERIAL_USES_PIXEL_DEPTH_OFFSET
float MeshPassPixelDepthOffsetDepth(MaterialInputs inputs) {
    float offset = EvaluateMaterialPixelDepthOffset(inputs);
    const float3 viewForward =
        float3(translatedWorldToView[0].z, translatedWorldToView[1].z, translatedWorldToView[2].z);
    if (MaterialPassIsOrthographicView()) {
        // 직교: view 깊이에 더하고(앞으로는 막는다) 다시 투영한다.
        const float pushed = max(offset, 0.0);
        const float4 clip =
            mul(float4(inputs.translatedWorldPosition + viewForward * pushed, 1.0), translatedWorldToClip);
        return clip.z / clip.w;
    }

#if !(defined(MATERIAL_PIXEL_DEPTH_OFFSET_LEGACY) && MATERIAL_PIXEL_DEPTH_OFFSET_LEGACY)
    // AlongCameraVector: 화면 가장자리에서 원근만큼 줄인다(UE PODM_CAMERAVECTOR).
    offset *= dot(-inputs.cameraVector, viewForward);
#endif
    return min(inputs.screenPosition.z / (inputs.screenPosition.w + offset), inputs.svPosition.z);
}
#endif
