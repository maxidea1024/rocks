// 머티리얼 메시 pass 공통 틀이다(Docs/Design/Renderer 21.3·21.6·21.9절, 엔진 셰이더 A07). 머티리얼
// pass 엔트리 원문(.rsf)이 RENDER_PATH_DEFERRED·RENDER_PATH_FORWARD_PLUS를 정의한 뒤 include한다.
// 공급 기능 VIEW·VERTEX·PRIMITIVE·LIGHT·SKY를 정의하고 머티리얼 문맥(MaterialContext) → 공급 함수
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
#define MATERIAL_SUPPLY_LIGHT 1
#define MATERIAL_SUPPLY_SKY 1
// 라이트맵 공급은 라이트맵 정책의 base pass만이다(30.7.8절). 나머지는 UE처럼 (0, 0)이다.
#include "/Engine/Shared/StaticLightingPolicy.h"
#if defined(STATIC_LIGHTING_POLICY)
#if STATIC_LIGHTING_POLICY == STATIC_LIGHTING_POLICY_LIGHTMAP
#define MATERIAL_SUPPLY_LIGHTMAP 1
#endif
#endif
// 이 pass에는 물체 경계의 구 불투명도 함수(MaterialPassSphericalObjectOpacity)가 있다. 함수는 머티리얼 문맥 뒤에
// 정의되므로 문맥의 생성 표가 이 표시를 보고 부른다. 표시가 없는 pass는 기본값 0을 쓴다.
#define MATERIAL_PASS_HAS_OBJECT_SPHERE 1

// 정점 입력이 더하는 공급 기능(입자)을 머티리얼 문맥보다 먼저 정한다(53.13절 4.2). 본문은 아래에서 다시 include한다.
#define VERTEX_INPUT_DECLARE_SUPPLY 1
#include "/Engine/Generated/VertexInput.rsh"
#undef VERTEX_INPUT_DECLARE_SUPPLY

#include "/Engine/Private/Material/MaterialContext.rsh"
#include "/Engine/Private/BasePass/MaterialPassSupply.rsh"
#include "/Engine/Private/BasePass/MaterialPassSkySupply.rsh"
// scene 공급(28.7절 RS5f)은 pass 원문이 MATERIAL_SUPPLY_SCENE을 정의했을 때만이다(투명·굴절 누적).
#if MATERIAL_SUPPLY_SCENE
#include "/Engine/Private/BasePass/MaterialPassSceneSupply.rsh"
#elif defined(MESH_PASS_RAY_DECALS)
// 광선이 맞은 자리의 CS는 화면의 텍스처 대신 그 자리에 쌓인 데칼을 읽는다.
#include "/Engine/Private/RayTracing/RayDecalSupply.rsh"
#endif
#include "/Engine/Private/BasePass/MaterialPassSphericalOpacity.rsh"
#if MATERIAL_SUPPLY_PARTICLE
#include "/Engine/Private/BasePass/MaterialPassParticleSupply.rsh"
#endif
#include "/Engine/Private/Material/MaterialCommon.rsh"
#include "/Engine/Private/Common/AlphaHoldout.rsh"
#include "/Engine/Private/Scene/InstanceViewDistance.rsh"

#define VERTEX_INPUT_POSITION_ONLY 0
#define VERTEX_INPUT_MATERIAL_PASS 1
#include "/Engine/Generated/VertexInput.rsh"

// Polyte가 미는 표면에는 pixel depth offset을 쓰지 않는다(Docs/Design/Polyte 9.1절).
#if MATERIAL_USES_DISPLACEMENT && (defined(MESH_PASS_POLYTE) || defined(MESH_PASS_POLYTE_RASTER))
#undef MATERIAL_USES_PIXEL_DEPTH_OFFSET
#define MATERIAL_USES_PIXEL_DEPTH_OFFSET 0
#endif

// PS가 깊이를 내는가다. Polyte는 래스터가 이미 옮긴 깊이를 남겼고 이 pass의 깊이 대상은 머티리얼 깊이라 내지 않는다.
#if MATERIAL_USES_PIXEL_DEPTH_OFFSET && !defined(MESH_PASS_POLYTE)
#define MESH_PASS_WRITES_DEPTH 1
#else
#define MESH_PASS_WRITES_DEPTH 0
#endif

#include "/Engine/Private/VirtualTexture/VirtualTextureFeedbackPass.rsh"

#if MATERIAL_USES_WPO
// 인스턴스의 WPO 끄기와 최대 변위를 적용한 오프셋이다(Renderer 53.5절 FU5 — UE GetMaterialWorldPositionOffset).
float3 MeshPassLimitWorldOffset(GpuSceneInstance instance, float3 offset) {
    float3 limited = GpuSceneClampWorldOffset(instance, offset);
#if !MATERIAL_ALWAYS_EVALUATE_WPO
    limited = GpuSceneEvaluatesWorldOffset(instance, MaterialPassWorldOffsetRange) ? limited : float3(0.0, 0.0, 0.0);
#endif
    return limited;
}
#endif

// 머티리얼 정점 함수(WPO)를 거친 카메라 상대 위치다. 모든 머티리얼 VS가 이 함수 하나로 위치를 만든다
// (21.3절 위치 불변 — depth·base pass의 Equal 깊이).
float3 MeshPassMaterialTranslatedPosition(VertexInputAttributes input, VertexInputIntermediates intermediates,
                                          out MaterialVertexResult result) {
    const MaterialVertexInputs inputs = VertexInputGetMaterialVertexInputs(input, intermediates);
    result = (MaterialVertexResult)0;
    EvaluateMaterialVertex(inputs, result);
#if MATERIAL_USES_WPO
    result.worldPositionOffset = MeshPassLimitWorldOffset(intermediates.instance, result.worldPositionOffset);
    precise const float3 translated = intermediates.translatedWorldPosition + result.worldPositionOffset;
#else
    precise const float3 translated = intermediates.translatedWorldPosition;
#endif
    return translated;
}

#if VERTEX_INPUT_PREVIOUS_POSITION
// 이전 프레임의 카메라 상대 위치다: 이전 변환의 위치에 이전 프레임 WPO를 더한다. 끄기와 최대 변위는 현재
// 프레임의 판정을 쓴다(UE도 판정은 하나다).
float3 MeshPassPreviousTranslatedPosition(VertexInputAttributes input, VertexInputIntermediates intermediates) {
    float3 translated = intermediates.previousTranslatedWorldPosition;
#if MATERIAL_USES_WPO
    const MaterialVertexInputs inputs = VertexInputGetMaterialVertexInputs(input, intermediates);
    MaterialVertexResult previous = (MaterialVertexResult)0;
    EvaluateMaterialVertexPrevious(inputs, previous);
    translated += MeshPassLimitWorldOffset(intermediates.instance, previous.worldPositionOffset);
#endif
    return translated;
}
#endif

// 머티리얼 VS의 clip 위치다. 하늘 재질은 직교 view에서 먼 평면보다 멀면 깊이를 먼 평면으로 막는다(53.6절 —
// UE BasePassVertexShader.usf:66 MATERIAL_IS_SKY). 직교는 w가 1이고 reversed-Z라 z < 0이 먼 평면 밖이다.
float4 MeshPassClipPosition(float3 translated) {
    float4 clipPosition = GpuSceneClipPosition(translated);
#if defined(MATERIAL_IS_SKY) && MATERIAL_IS_SKY
    clipPosition.z = MaterialPassIsOrthographicView() ? max(clipPosition.z, 0.0) : clipPosition.z;
#endif
    return clipPosition;
}

// 정점 입력이 정한 래스터 위치의 clip 위치다(구 불투명도 sprite만 표면 위치와 다르다 — 53.13절, UE
// VertexFactoryGetRasterizedWorldPosition). 그리기 거리 밖의 인스턴스는 clip 공간 밖으로 보낸다(55.5절).
float4 MeshPassRasterClipPosition(VertexInputIntermediates intermediates, float3 translated) {
    const float4 clipPosition = MeshPassClipPosition(VertexInputGetRasterPosition(intermediates, translated));
    return InstanceClipInView(intermediates.instance, VertexInputDrawLimits(intermediates.instance), clipPosition);
}

// 머티리얼 VS의 픽셀 입력 전체다.
VertexInputVaryings MeshPassMaterialVertex(VertexInputAttributes input, uint instanceId) {
    const VertexInputIntermediates intermediates = VertexInputGetIntermediates(input, instanceId);
    MaterialVertexResult result;
    const float3 translated = MeshPassMaterialTranslatedPosition(input, intermediates, result);
    return VertexInputGetVaryings(input, intermediates, result, translated,
                                  MeshPassRasterClipPosition(intermediates, translated));
}

// WPO를 더하지 않고 그리기 거리로도 버리지 않는 픽셀 입력이다. 카메라와 상관없는 표면을 남기는 pass(Radia 카드 —
// Renderer 37.5g절 3.1, 가상 텍스처의 페이지 — VirtualTexture 6.3절)가 쓴다.
VertexInputVaryings MeshPassMaterialVertexWithoutOffset(VertexInputAttributes input, uint instanceId) {
    const VertexInputIntermediates intermediates = VertexInputGetIntermediates(input, instanceId);
    // 보간하는 머티리얼 값(UV 등)만 쓴다.
    const MaterialVertexInputs inputs = VertexInputGetMaterialVertexInputs(input, intermediates);
    MaterialVertexResult result = (MaterialVertexResult)0;
    EvaluateMaterialVertex(inputs, result);
    const float3 translated = intermediates.translatedWorldPosition;
    return VertexInputGetVaryings(input, intermediates, result, translated,
                                  MeshPassClipPosition(VertexInputGetRasterPosition(intermediates, translated)));
}

// 머티리얼 VS의 픽셀 입력 전체와 정점 world 법선이다(UE VertexParameters.TangentToWorld[2] — 정점 조명, Renderer
// 52.12절 TLV6b2).
VertexInputVaryings MeshPassMaterialVertexWithNormal(VertexInputAttributes input, uint instanceId,
                                                     out float3 worldNormal) {
    const VertexInputIntermediates intermediates = VertexInputGetIntermediates(input, instanceId);
    MaterialVertexResult result;
    const float3 translated = MeshPassMaterialTranslatedPosition(input, intermediates, result);
    worldNormal = VertexInputGetWorldNormal(intermediates);
    return VertexInputGetVaryings(input, intermediates, result, translated,
                                  MeshPassRasterClipPosition(intermediates, translated));
}

// 머티리얼 VS의 clip 위치만이다(픽셀 셰이더가 머티리얼 값을 읽지 않는 depth — UE TDepthOnlyVS의 위치 전용 출력).
float4 MeshPassMaterialClipPosition(VertexInputAttributes input, uint instanceId) {
    const VertexInputIntermediates intermediates = VertexInputGetIntermediates(input, instanceId);
    MaterialVertexResult result;
    return MeshPassRasterClipPosition(intermediates,
                                      MeshPassMaterialTranslatedPosition(input, intermediates, result));
}

// 픽셀 문맥 구조체(노멀·반사 벡터까지)다.
MaterialInputs MeshPassMaterialPixelInputs(VertexInputVaryings varyings, bool isFrontFace) {
    BeginMaterialVirtualTexture(varyings.position.xy);
    MaterialInputs inputs = VertexInputGetMaterialInputs(varyings, isFrontFace);
#if MATERIAL_SUPPLY_LIGHTMAP && !MATERIAL_ANALYTIC_DERIVATIVES
    MaterialPassLightmapUv = VertexInputGetLightmapUv(varyings);
#endif
    VertexInputFinishMaterialInputs(inputs);
    return inputs;
}

// 마스크 머티리얼의 버림이다(UE clip(OpacityMask − ClipValue) — DepthOnlyPixelShader.usf·
// BasePassPixelShader.usf). 마스크가 아니면 아무것도 하지 않는다. Polyte의 보이는 픽셀은 래스터가 이미 버리고 남긴
// 것이라 다시 버리지 않는다.
void MeshPassClipMask(MaterialInputs inputs) {
#if MATERIAL_USES_OPACITY_MASK && !defined(MESH_PASS_POLYTE)
    clip(EvaluateMaterialOpacityMask(inputs) - MATERIAL_OPACITY_MASK_CLIP);
#endif
}

#if MATERIAL_USE_ALPHA_TO_COVERAGE
// masked coverage 표다(Renderer 31.10절 RS8c1, UE GetDerivativeCoverageFromMask —
// MaterialTemplate.ush:4603–4614). C++ Renderer/MsaaResolve.h의 MaskedCoverageThresholds·
// MaskedCoverageBits와 같은 값이다.
static const uint MeshPassMaskedCoverageSteps = 8;
static const float MeshPassMaskedCoverageThresholds[MeshPassMaskedCoverageSteps] = {
    0.010, 0.125, 0.250, 0.375, 0.500, 0.625, 0.750, 0.875};
static const uint MeshPassMaskedCoverageBits[MeshPassMaskedCoverageSteps] = {
    0x08u, 0x18u, 0x19u, 0x39u, 0x3Du, 0x7Du, 0x7Fu, 0xFFu};
// 1표본 view의 coverage다(UE DiscardMaterialWithPixelCoverage의 0xF).
static const uint MeshPassFullCoverage = 0xFu;

// alpha-to-coverage masked 머티리얼의 SV_Coverage다(UE DiscardMaterialWithPixelCoverage —
// MaterialTemplate.ush:4618–4636). MSAA view(View msaaSampleCount > 1)는 mask를 (mask − clip) ÷
// (1 − clip)로 고쳐 표의 bit를 고르고 0이면 버린다. 1표본이면 보통 clip 뒤 MeshPassFullCoverage다. View
// 표본 수는 대상 표본 수와 같아야 한다(14장 계약 — 렌더러가 그리기 기록 때 대조한다).
uint MeshPassMaskedCoverage(MaterialInputs inputs) {
    const float mask = EvaluateMaterialOpacityMask(inputs);
    if (msaaSampleCount > 1u) {
        const float adjusted = (mask - MATERIAL_OPACITY_MASK_CLIP) / (1.0 - MATERIAL_OPACITY_MASK_CLIP);
        uint coverage = 0u;
        [unroll]
        for (uint step = 0u; step < MeshPassMaskedCoverageSteps; ++step) {
            coverage = adjusted > MeshPassMaskedCoverageThresholds[step] ? MeshPassMaskedCoverageBits[step]
                                                                          : coverage;
        }

        clip((float)coverage - 0.5);
        return coverage;
    }

    clip(mask - MATERIAL_OPACITY_MASK_CLIP);
    return MeshPassFullCoverage;
}
#endif

// PDO를 더한 장치 깊이를 내고 셰이딩 위치를 그 깊이의 점으로 옮긴다(UE
// ApplyPixelDepthOffsetToMaterialParameters — MaterialTemplate.ush:4839–4910). 카메라에서 멀어지는 쪽으로만
// 민다(원래 깊이로 clamp). prepass와 base pass가 같은 함수를 써야 Equal 깊이가 맞는다(14.1절). 방향 모드는
// 생성 원문 정의 MATERIAL_PIXEL_DEPTH_OFFSET_LEGACY(MSR24)를 따르고, 정의가 오기 전에는 머티리얼
// 기본값(AlongCameraVector — MaterialTraitsDesc)이다(21.9절).
//
// 셰이딩 위치(translatedWorldPosition)는 화소 광선 위에서 기록한 깊이가 나타내는 점으로 옮긴다(Renderer
// 25.3절 — Deferred 조명이 깊이에서 복원하는 위치와 같아 두 경로가 같은 위치로 조명한다). UE는 절대 world
// 위치만 옮기고 forward 조명은 옮기지 않은 카메라 상대 위치를 쓰며, 원근 모드의 이동 거리도 깊이 변화와
// 원근 배율만큼 다르다 — Rocks는 두 경로를 맞추려고 깊이와 일치하는 점을 쓴다. 머티리얼 평가 뒤에
// 부른다(표면 값은 바뀌지 않는다 — UE와 같다). 위치만 갱신하고 screenPosition·svPosition의 w(직교면
// z)는 두지 않는다(UE는 갱신한다) — PDO 뒤에 그 값을 읽는 소비자(안개·데칼 등)가 생기면 같이 옮긴다.
#if MATERIAL_USES_PIXEL_DEPTH_OFFSET
float MeshPassApplyPixelDepthOffset(inout MaterialInputs inputs) {
    float offset = EvaluateMaterialPixelDepthOffset(inputs);
    const float3 viewForward =
        float3(translatedWorldToView[0].z, translatedWorldToView[1].z, translatedWorldToView[2].z);
    if (MaterialPassIsOrthographicView()) {
        // 직교: view 깊이에 더하고(앞으로는 막는다) 다시 투영한다.
        const float pushed = max(offset, 0.0);
        inputs.translatedWorldPosition += viewForward * pushed;
        const float4 clip = mul(float4(inputs.translatedWorldPosition, 1.0), translatedWorldToClip);
        return clip.z / clip.w;
    }

#if !(defined(MATERIAL_PIXEL_DEPTH_OFFSET_LEGACY) && MATERIAL_PIXEL_DEPTH_OFFSET_LEGACY)
    // AlongCameraVector: 화면 가장자리에서 원근만큼 줄인다(UE PODM_CAMERAVECTOR).
    offset *= dot(-inputs.cameraVector, viewForward);
#endif
    const float depth = min(inputs.screenPosition.z / (inputs.screenPosition.w + offset), inputs.svPosition.z);
    // 카메라는 translated world 원점이다 — 화소 광선 위 view 깊이 w + max(offset, 0)인 점이다(깊이 clamp와
    // 같은 조건).
    inputs.translatedWorldPosition *= (inputs.screenPosition.w + max(offset, 0.0)) / inputs.screenPosition.w;
    return depth;
}
#endif

// 이 그리기가 primitive alpha holdout인가다(46.5절 HO2 — UE bIsHoldout = primitive flag HOLDOUT ∧
// View.bPrimitiveAlphaHoldoutEnabled, BasePassPixelShader.usf:1004–1009). base pass가 장면 색
// (0, 0, 0, 1)을 쓴다(알파 1 = 배경 — 출력 알파에서 투명).
bool MeshPassPrimitiveAlphaHoldout() {
    return (MeshDraw.drawFlags & MESH_DRAW_FLAG_ALPHA_HOLDOUT) != 0u && ViewPrimitiveAlphaHoldout();
}

// ---- 단계의 입출력(base pass 진입 함수가 쓴다) ----
// 정점 입력이 스스로 정하는 VS 입력, VS → PS 값과 그 함수다. Polyte만 다르다.
#if defined(MESH_PASS_POLYTE)
#include "/Engine/Private/BasePass/MeshPassPolyte.rsh"
#else
typedef VertexInputAttributes MeshPassVertexInput;
typedef VertexInputVaryings MeshPassPixelInput;

MeshPassPixelInput MeshPassStageVertex(MeshPassVertexInput input, uint instanceId) {
    return MeshPassMaterialVertex(input, instanceId);
}

MaterialInputs MeshPassStagePixelInputs(MeshPassPixelInput varyings, bool isFrontFace) {
    return MeshPassMaterialPixelInputs(varyings, isFrontFace);
}

// 그리는 물체의 GPU Scene 행이다.
uint MeshPassStageInstanceIndex(MeshPassPixelInput varyings) {
    return VertexInputGetInstanceIndex(varyings);
}
#endif
