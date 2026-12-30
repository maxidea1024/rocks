// 정적 메시 정점 입력 타입 StaticMesh의 원문이다(Docs/Design/Renderer 21.5·21.6.1절). 정점 입력 축 셰이더는
// 이 파일을 직접 include하지 않고 /Engine/Generated/VertexInput.rsh를 include한다(셰이더 컴파일러가 job의
// 정점 입력 타입 원문으로 잇는다 — VS·PS 모두).
//
// pass가 include 전에 정의한다:
//   VERTEX_INPUT_POSITION_ONLY  1이면 위치만 읽는다(위치 전용 depth·velocity — 머티리얼 없음).
//   VERTEX_INPUT_MATERIAL_PASS  1이면 머티리얼 문맥 채우기와 정점 → 픽셀 출력을 더한다. 이때
//                               MaterialCommon.rsh(생성 머티리얼 원문 포함)와 MaterialPassSupply.rsh 뒤에
//                               include해야 한다.
//   VERTEX_INPUT_LIGHTMAP_TEXEL  1이면 라이트맵 UV를 texel 좌표로 준다(밀도 보기 — Ignis 14.19.3절). 정의하지
//                               않으면 0이다. 주는 정점 입력(정적·스플라인 메시)은 VERTEX_INPUT_HAS_LIGHTMAP_TEXEL을 1로
//                               정의한다: 위치 전용은 GetVertexInputLightmapTexel, 머티리얼 pass는
//                               VertexInputGetLightmapUv가 texel 좌표다. 나머지는 pass가 "받지 않음"으로 그린다.
//   VERTEX_INPUT_PREVIOUS_POSITION  1이면 이전 프레임 위치(이전 WPO 포함)를 픽셀로 보낸다(머티리얼
//                               velocity — Renderer 53.5절 FU5). 정의하지 않으면 0이다.
//
// 머티리얼 pass 계약(정점 입력 타입마다 같은 이름 — 다른 정점 입력 타입도 같은 함수를 준다):
//   VertexInputIntermediates VertexInputGetIntermediates(VertexInputAttributes, uint instanceId)
//   MaterialVertexInputs VertexInputGetMaterialVertexInputs(VertexInputAttributes, VertexInputIntermediates)
//   float3 VertexInputGetWorldNormal(VertexInputIntermediates)  (정점 조명 — Renderer 52.12절 TLV6b2)
//   float4 VertexInputDrawLimits(GpuSceneInstance)  (정점 셰이더가 거리로 버릴 때 보는 값 — Renderer 55.5절)
//   VertexInputVaryings VertexInputGetVaryings(VertexInputAttributes, VertexInputIntermediates,
//                                              MaterialVertexResult, float3 translated, float4 clip)
//   void VertexInputSetPreviousPosition(inout VertexInputVaryings, float3)와
//   float3 VertexInputGetPreviousPosition(VertexInputVaryings)  (VERTEX_INPUT_PREVIOUS_POSITION 1만)
//   MaterialInputs VertexInputGetMaterialInputs(VertexInputVaryings, bool isFrontFace)
//   uint VertexInputGetInstanceIndex(VertexInputVaryings)
//   float2 VertexInputGetLightmapUv(VertexInputVaryings)  (STATIC_LIGHTING_POLICY가 라이트맵인 base pass만 —
//                              Renderer 30.6.3절 RS7e1, 이 정점 입력에만 있다)
//   void VertexInputFinishMaterialInputs(inout MaterialInputs)  (EvaluateMaterialNormal → 반사 벡터)
//
// STATIC_MESH_PARTICLE이 1이면 mesh 입자다(PlumeMesh — Renderer 53.13c절 FU13c). instance 번호는 입자이고, 메시 →
// 월드 변환은 입자마다 만든 값(MaterialPassParticle.transform)이다. 물체는 레코드가 정한 GPU Scene 행 하나다.
// STATIC_MESH_POLYTE가 1이면 픽셀 셰이더가 정점 셋을 이 함수들로 계산해 스스로 보간한다(PolyteVertexInput.rsh).
// pass가 VERTEX_INPUT_INTERPOLATES를 1로 정의해도 그 보간 함수 VertexInputInterpolate가 있다(RayTracing/RayOpacity.rsf).
// STATIC_MESH_SPLINE이 1이면 정점을 곡선을 따라 휜다(SplineMesh — Renderer 56.5절).
// 첫 include(VERTEX_INPUT_DECLARE_SUPPLY)는 공급 기능만 정한다(53.13절 4.2). 이 정점 입력은 인스턴스 묶음을 받는다
// (Renderer 55.4절).
// STATIC_MESH_TARGET_QUAD가 1이면 render target을 덮는 사각형이다(RenderTargetQuad — RenderTargetTexture 7.3절).
#if defined(VERTEX_INPUT_DECLARE_SUPPLY)
#define MATERIAL_SUPPLY_INSTANCE_GROUP 1
#else
#pragma once

#if !defined(VERTEX_INPUT_POSITION_ONLY) || !defined(VERTEX_INPUT_MATERIAL_PASS)
#error "VERTEX_INPUT_POSITION_ONLY and VERTEX_INPUT_MATERIAL_PASS must be defined before the vertex input"
#endif

#if VERTEX_INPUT_POSITION_ONLY && VERTEX_INPUT_MATERIAL_PASS
#error "a material pass cannot use the position-only vertex input"
#endif

#ifndef STATIC_MESH_PARTICLE
#define STATIC_MESH_PARTICLE 0
#endif

#ifndef STATIC_MESH_POLYTE
#define STATIC_MESH_POLYTE 0
#endif

#ifndef VERTEX_INPUT_INTERPOLATES
#define VERTEX_INPUT_INTERPOLATES STATIC_MESH_POLYTE
#endif

#define STATIC_MESH_POSITION_ONLY VERTEX_INPUT_POSITION_ONLY
#if VERTEX_INPUT_MATERIAL_PASS && STATIC_MESH_PARTICLE && MATERIAL_NUM_TEXCOORDS == 0
// SubUV가 메시 UV 채널 0을 읽으므로 한 쌍은 늘 읽는다.
#define STATIC_MESH_TEXCOORD_PAIRS 1
#elif VERTEX_INPUT_MATERIAL_PASS
// 머티리얼이 읽는 UV 채널 수의 쌍(생성 원문 — 21.5절).
#define STATIC_MESH_TEXCOORD_PAIRS ((MATERIAL_NUM_TEXCOORDS + 1) / 2)
#elif !VERTEX_INPUT_POSITION_ONLY
#define STATIC_MESH_TEXCOORD_PAIRS 0
#endif

#include "/Engine/Shared/StaticLightingPolicy.h"
#if VERTEX_INPUT_MATERIAL_PASS && defined(STATIC_LIGHTING_POLICY)
#if STATIC_LIGHTING_POLICY == STATIC_LIGHTING_POLICY_LIGHTMAP && !STATIC_MESH_PARTICLE
#define STATIC_MESH_LIGHTMAP_TEXCOORD 1
#endif
#endif

#ifndef VERTEX_INPUT_LIGHTMAP_TEXEL
#define VERTEX_INPUT_LIGHTMAP_TEXEL 0
#endif
#if VERTEX_INPUT_LIGHTMAP_TEXEL && defined(STATIC_LIGHTING_POLICY)
#error "VERTEX_INPUT_LIGHTMAP_TEXEL cannot be combined with a static lighting policy"
#endif
#if VERTEX_INPUT_LIGHTMAP_TEXEL && !STATIC_MESH_SKINNED && !STATIC_MESH_PARTICLE
#define STATIC_MESH_LIGHTMAP_TEXCOORD 1
#define VERTEX_INPUT_HAS_LIGHTMAP_TEXEL 1
#endif

#include "/Engine/Private/VertexInput/StaticMeshVertexFetch.rsh"
#include "/Engine/Private/Common/ViewModeIds.rsh"

#if VERTEX_INPUT_MATERIAL_PASS

// CustomizedUv 보간 float4 수(UV 둘이 하나)와 정점 → 픽셀 출력 배치(21.5절)다. TEXCOORD 번호는 16 미만
// (셰이더 시스템 7.2절 7항): 0–4 고정, 5 WPO 전 위치, 6–9 UV, 10–15 사용자 보간.
#define STATIC_MESH_CUSTOMIZED_UV_PAIRS ((MATERIAL_NUM_CUSTOMIZED_UVS + 1) / 2)
#define STATIC_MESH_MAX_INTERPOLANT_VECTORS 6

#if STATIC_MESH_CUSTOMIZED_UV_PAIRS > 4
#error "more than 8 customized UVs"
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > STATIC_MESH_MAX_INTERPOLANT_VECTORS
#error "the material uses more vertex interpolators than the StaticMesh vertex input can pass (see Renderer 21.5, MSR22)"
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > STATIC_MESH_MAX_INTERPOLANT_VECTORS - VERTEX_INPUT_TRANSLUCENCY_SLOTS
#error "PerVertex translucency lighting needs the top vertex interpolator slots (see Renderer 52.12 TLV6b)"
#endif

// 이전 프레임 위치의 TEXCOORD 번호다(0 = 보내지 않음). WPO가 없으면 5, 있으면 15다. 머티리얼 보간은
// MATERIAL_MAX_INTERPOLANT_VECTORS(4)까지라 15는 늘 비어 있다(정점 반투명 조명 자리 — velocity pass에는 없다).
#ifndef VERTEX_INPUT_PREVIOUS_POSITION
#define VERTEX_INPUT_PREVIOUS_POSITION 0
#endif
#if !VERTEX_INPUT_PREVIOUS_POSITION
#define STATIC_MESH_PREVIOUS_POSITION_SLOT 0
#elif !MATERIAL_USES_WPO
#define STATIC_MESH_PREVIOUS_POSITION_SLOT 5
#else
#define STATIC_MESH_PREVIOUS_POSITION_SLOT 15
#endif
#if STATIC_MESH_PREVIOUS_POSITION_SLOT == 15 && MATERIAL_MAX_INTERPOLANT_VECTORS >= STATIC_MESH_MAX_INTERPOLANT_VECTORS
#error "the previous position uses the top vertex interpolator slot (see Renderer 53.5)"
#endif

// 라이트맵 UV의 자리다: 14, 정점 반투명 조명이 14·15를 모두 쓰면 그 둘의 남는 성분 w다(Renderer 30.7.4절 RS7e5b).
#if STATIC_MESH_LIGHTMAP_TEXCOORD && VERTEX_INPUT_TRANSLUCENCY_VARYINGS == 2
#define STATIC_MESH_LIGHTMAP_IN_TRANSLUCENCY 1
#else
#define STATIC_MESH_LIGHTMAP_IN_TRANSLUCENCY 0
#endif
#if STATIC_MESH_LIGHTMAP_TEXCOORD && MATERIAL_NUM_INTERPOLANT_VECTORS > 4
#error "the lightmap texture coordinate uses vertex interpolator slot 14 (see Renderer 30.6.3)"
#endif

// tangentToWorld0.w(pass 전용 값)의 기본값이다.
static const float VertexInputPassScalarDefault = 1.0;

// 단계 사이 struct는 SV_Position을 맨 앞에, 그 뒤 TEXCOORDn을 n 오름차순으로 둔다(셰이더 시스템 7.2절 7항).
struct VertexInputVaryings {
    // clip 위치(jitter 포함)다. precise다(21.3절 위치 불변 — SPIR-V 경로는 Invariant 장식, 7.2절 8항).
    precise float4 position : SV_Position;
#if STATIC_MESH_PARTICLE
    // 카메라 상대 위치(WPO 포함)와 메시 UV0의 u다. v는 tangentToWorld2.w다(SubUV — Renderer 53.13c절 5.2).
    float4 translatedWorldPosition : TEXCOORD0;
#else
    // 카메라 상대 위치(WPO 포함)다.
    float3 translatedWorldPosition : TEXCOORD0;
#endif
    // T′와 N′·부호(w)다(UE TangentToWorld0·2). tangentToWorld0.w는 pass 전용 값 한 칸이다(TEXCOORD0–15가
    // 모두 차 있어 남는 성분에 싣는다 — 기본 1, 반투명·물 pass는 정점 구름 그림자, Renderer 44.5d절 VC4b3b).
    float4 tangentToWorld0 : TEXCOORD1;
    float4 tangentToWorld2 : TEXCOORD2;
    float4 vertexColor : TEXCOORD3;
    // GPU Scene 인스턴스 번호(픽셀 PRIMITIVE 값)다. mesh 입자는 입자 번호와 기저 부호 bit(ParticleMeshNegativeBasisBit)다.
    nointerpolation uint instanceIndex : TEXCOORD4;
#if MATERIAL_USES_WPO
    // WPO 전 위치다(NoShaderOffsets 값 — WPO가 없으면 위 위치와 같아 보내지 않는다).
    float3 translatedWorldPositionNoOffsets : TEXCOORD5;
#endif
#if STATIC_MESH_PREVIOUS_POSITION_SLOT == 5
    // 이전 프레임의 카메라 상대 위치(이전 WPO 포함)다.
    float3 previousTranslatedWorldPosition : TEXCOORD5;
#endif
#if STATIC_MESH_CUSTOMIZED_UV_PAIRS > 0
    float4 texCoords0 : TEXCOORD6;
#endif
#if STATIC_MESH_CUSTOMIZED_UV_PAIRS > 1
    float4 texCoords1 : TEXCOORD7;
#endif
#if STATIC_MESH_CUSTOMIZED_UV_PAIRS > 2
    float4 texCoords2 : TEXCOORD8;
#endif
#if STATIC_MESH_CUSTOMIZED_UV_PAIRS > 3
    float4 texCoords3 : TEXCOORD9;
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 0
    float4 interpolant0 : TEXCOORD10;
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 1
    float4 interpolant1 : TEXCOORD11;
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 2
    float4 interpolant2 : TEXCOORD12;
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 3
    float4 interpolant3 : TEXCOORD13;
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 4
    float4 interpolant4 : TEXCOORD14;
#endif
#if STATIC_MESH_LIGHTMAP_TEXCOORD && !STATIC_MESH_LIGHTMAP_IN_TRANSLUCENCY
    // atlas 좌표로 바꾼 라이트맵 UV다. 머티리얼 보간은 MATERIAL_MAX_INTERPOLANT_VECTORS(4)까지라 이 자리는 늘 비어 있다.
    float2 lightmapUv : TEXCOORD14;
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 5
    float4 interpolant5 : TEXCOORD15;
#endif
#if STATIC_MESH_PREVIOUS_POSITION_SLOT == 15
    float3 previousTranslatedWorldPosition : TEXCOORD15;
#endif
#if VERTEX_INPUT_TRANSLUCENCY_VARYINGS == 2
    // 정점 반투명 조명 볼륨 벡터다(Renderer 52.12절 TLV6b1 — 볼륨 조명 투명 pass의 PerVertex 방식만, UE
    // AmbientLightingVector·DirectionalLightingVector). TEXCOORD 번호는 16 미만이라(셰이더 시스템 7.2절 7항) 사용자
    // 보간의 맨 위 자리(VERTEX_INPUT_TRANSLUCENCY_SLOTS개)를 쓴다 — 머티리얼 보간이 그 자리까지 쓰면 컴파일 오류(UE에
    // 없는 한도, 52.12절 TLV6b 차이)다.
#if STATIC_MESH_LIGHTMAP_IN_TRANSLUCENCY
    // w 둘은 라이트맵 UV다.
    float4 translucencyVolumeAmbient : TEXCOORD14;
    float4 translucencyVolumeDirectional : TEXCOORD15;
#else
    float3 translucencyVolumeAmbient : TEXCOORD14;
    float3 translucencyVolumeDirectional : TEXCOORD15;
#endif
#elif VERTEX_INPUT_TRANSLUCENCY_VARYINGS == 1
    float3 translucencyVolumeAmbient : TEXCOORD15;
#elif VERTEX_INPUT_TRANSLUCENCY_VARYINGS == 3
    // 정점 forward 확산 직접광(흰 확산 — Renderer 52.12절 TLV6b2, UE VertexDiffuseLighting)이다.
    float3 translucencyVertexDiffuse : TEXCOORD15;
#endif
};

// 정점 단계 중간값이다.
struct VertexInputIntermediates {
    uint instanceIndex;
    GpuSceneInstance instance;
    // local 위치(skinned는 skin한 값)·이전 프레임 local 위치다.
    float3 localPosition;
    float3 previousLocalPosition;
    // 카메라 상대 위치(WPO 전)·이전 프레임 위치다.
    float3 translatedWorldPosition;
    float3 previousTranslatedWorldPosition;
    StaticMeshTangentBasis basis;
};

// 메시 local → world 변환이다. mesh 입자가 아니면 물체의 변환이다.
GpuSceneInstance StaticMeshTransform(VertexInputIntermediates intermediates) {
#if STATIC_MESH_PARTICLE
    return MaterialPassParticle.transform;
#else
    return intermediates.instance;
#endif
}

VertexInputIntermediates VertexInputGetIntermediates(VertexInputAttributes input, uint instanceId) {
    VertexInputIntermediates intermediates;
#if STATIC_MESH_PARTICLE
    intermediates.instanceIndex = ParticleInstanceIndex(instanceId);
    intermediates.instance = LoadGpuSceneInstance(ParticleGpuSceneRow());
    MaterialPassInstance = intermediates.instance;
    LoadMaterialPassParticle(intermediates.instanceIndex);
#else
    intermediates.instanceIndex = GetVertexInputInstanceIndex(instanceId);
    intermediates.instance = LoadVertexInputInstance(intermediates.instanceIndex);
#endif
    intermediates.localPosition = GetVertexInputLocalPosition(input, intermediates.instance);
    intermediates.previousLocalPosition = GetVertexInputPreviousLocalPosition(input, intermediates.instance);
    intermediates.translatedWorldPosition =
        GpuSceneTranslatedWorldPosition(StaticMeshTransform(intermediates), intermediates.localPosition);
    intermediates.previousTranslatedWorldPosition =
        GpuScenePreviousTranslatedWorldPosition(StaticMeshTransform(intermediates),
                                                intermediates.previousLocalPosition);
#if STATIC_MESH_PARTICLE
    // 입자 배율이 0인 축이 있어도 법선이 남게 배율을 뺀 축을 쓴다(UE LocalToWorldNoScale).
    const float3x3 basisAxes = MaterialPassParticle.axesToWorld;
#else
    const float3x3 basisAxes = GpuSceneLocalToWorldLinear(intermediates.instance);
#endif
    intermediates.basis =
        GetVertexInputTangentBasis(input, intermediates.instance, basisAxes,
                                   GpuSceneDeterminantSign(StaticMeshTransform(intermediates)));
    return intermediates;
}

// 정점 world 법선이다(UE VertexParameters.TangentToWorld[2] — 정점 조명, Renderer 52.12절 TLV6b2).
float3 VertexInputGetWorldNormal(VertexInputIntermediates intermediates) {
    return normalize(intermediates.basis.normal);
}

// 정점 문맥 구조체를 채우고 공급 상태(인스턴스·정점 UV)를 둔다(21.6.1절).
MaterialVertexInputs VertexInputGetMaterialVertexInputs(VertexInputAttributes input,
                                                        VertexInputIntermediates intermediates) {
    MaterialPassInstance = intermediates.instance;
#if MATERIAL_SUPPLY_INSTANCE_GROUP
    MaterialPassSetInstanceGroup(intermediates.instanceIndex);
#if STATIC_MESH_POLYTE
    // UE Nanite의 정점 평가는 primitive 행렬을 쓴다(USE_INSTANCE_CULLING이 0이다).
    MaterialPassLocalToWorldSpace = MaterialPassObject;
#else
    MaterialPassLocalToWorldSpace = MaterialPassInstance;
#endif
#endif
    [unroll] for (uint channel = 0; channel < MATERIAL_MAX_TEXCOORDS; ++channel) {
        MaterialPassTexCoords[channel] = GetVertexInputTexCoord(input, channel);
    }

    const GpuSceneInstance instance = intermediates.instance;
    const GpuSceneInstance transform = StaticMeshTransform(intermediates);
    const float3 relative = GpuSceneRelativePosition(transform.localToRelative0, transform.localToRelative1,
                                                     transform.localToRelative2, intermediates.localPosition);
    const float3 previousRelative =
        GpuSceneRelativePosition(transform.previousLocalToRelative0, transform.previousLocalToRelative1,
                                 transform.previousLocalToRelative2, intermediates.previousLocalPosition);
    const float3 previousActor = GpuScenePreviousActorRelative(MaterialPassObject);

    MaterialVertexInputs inputs = (MaterialVertexInputs)0;
    MATERIAL_PASS_FILL_VIEW_FIELDS(inputs);
    MATERIAL_PASS_FILL_PREVIOUS_VIEW_FIELDS(inputs);
    MATERIAL_PASS_FILL_PRIMITIVE_FIELDS(inputs);
    inputs.previousActorPosition = MaterialPassDoubleFromParts(instance.previousPositionHigh, previousActor);
    inputs.previousActorTranslatedPosition =
        (instance.previousPositionHigh - prevCameraPositionHigh) + (previousActor - prevCameraPositionLow);
    inputs.vertexColor = GetVertexInputColor(input);
    inputs.vertexNormal = intermediates.basis.normal;
    inputs.vertexTangent = intermediates.basis.tangent;
    inputs.tangentToWorld = StaticMeshTangentToWorld(intermediates.basis.tangent, intermediates.basis.normal,
                                                     intermediates.basis.sign);
    inputs.translatedWorldPosition = intermediates.translatedWorldPosition;
    inputs.previousTranslatedWorldPosition = intermediates.previousTranslatedWorldPosition;
    inputs.worldPosition = MaterialPassDoubleFromParts(transform.positionHigh, relative);
    inputs.previousWorldPosition = MaterialPassDoubleFromParts(transform.previousPositionHigh, previousRelative);
    inputs.worldPositionNoShaderOffsets = inputs.worldPosition;
    inputs.localPosition = intermediates.localPosition;
    inputs.previousLocalPosition = intermediates.previousLocalPosition;
#if STATIC_MESH_PARTICLE
    MaterialPassLocalToWorldSpace = transform;
    const float4 subUvs = MaterialPassParticleMeshSubUvs(GetVertexInputTexCoord(input, 0u));
    MATERIAL_PASS_FILL_PARTICLE_FIELDS(inputs, MaterialPassParticleColorValue(), subUvs);
    inputs.previousParticlePositionTranslated = MaterialPassPreviousParticleCenter();
    inputs.primitivePosition =
        MaterialPassTranslatedWorldPositionToLocal(instance, intermediates.translatedWorldPosition);
    inputs.previousPrimitivePosition =
        MaterialPassPreviousTranslatedWorldPositionToLocal(instance, intermediates.previousTranslatedWorldPosition);
#else
    inputs.primitivePosition = intermediates.localPosition;
    inputs.previousPrimitivePosition = intermediates.previousLocalPosition;
#if MATERIAL_SUPPLY_INSTANCE_GROUP
    // 묶음의 primitive 공간은 메시 공간이 아니다.
    if (instance.group != 0u) {
#if !STATIC_MESH_POLYTE
        // 정점 단계의 물체 위치는 인스턴스의 원점이다(UE MaterialTemplate.ush:1878–1899, ISM은
        // EnableObjectWorldPositionFix가 꺼진다). translated 값과 픽셀 단계는 묶음의 경계 중심이다.
        inputs.objectPosition = MaterialPassDoubleFromParts(instance.positionHigh, GpuSceneRelativeOrigin(instance));
#endif
        inputs.primitivePosition =
            MaterialPassTranslatedWorldPositionToLocal(MaterialPassObject, intermediates.translatedWorldPosition);
        inputs.previousPrimitivePosition = MaterialPassPreviousTranslatedWorldPositionToLocal(
            MaterialPassObject, intermediates.previousTranslatedWorldPosition);
    }
#endif
#endif
    inputs.screenPosition = GpuSceneClipPosition(intermediates.translatedWorldPosition);
    return inputs;
}

// 정점 → 픽셀 출력이다. translatedWorldPosition은 WPO를 더한 최종 위치다.
VertexInputVaryings VertexInputGetVaryings(VertexInputAttributes input, VertexInputIntermediates intermediates,
                                           MaterialVertexResult result, float3 translatedWorldPosition,
                                           float4 clipPosition) {
    VertexInputVaryings varyings = (VertexInputVaryings)0;
    varyings.position = clipPosition;
    varyings.tangentToWorld0 = float4(intermediates.basis.tangent, VertexInputPassScalarDefault);
#if STATIC_MESH_PARTICLE
    const float2 uv0 = GetVertexInputTexCoord(input, 0u);
    varyings.translatedWorldPosition = float4(translatedWorldPosition, uv0.x);
    varyings.tangentToWorld2 = float4(intermediates.basis.normal, uv0.y);
    varyings.instanceIndex =
        intermediates.instanceIndex | (intermediates.basis.sign < 0.0 ? ParticleMeshNegativeBasisBit : 0u);
#else
    varyings.translatedWorldPosition = translatedWorldPosition;
    varyings.tangentToWorld2 = float4(intermediates.basis.normal, intermediates.basis.sign);
    varyings.instanceIndex = intermediates.instanceIndex;
#endif
    varyings.vertexColor = GetVertexInputColor(input);
#if MATERIAL_USES_WPO
    varyings.translatedWorldPositionNoOffsets = intermediates.translatedWorldPosition;
#endif
#if STATIC_MESH_CUSTOMIZED_UV_PAIRS > 0
    varyings.texCoords0 = float4(result.customizedUvs[0], result.customizedUvs[1]);
#endif
#if STATIC_MESH_CUSTOMIZED_UV_PAIRS > 1
    varyings.texCoords1 = float4(result.customizedUvs[2], result.customizedUvs[3]);
#endif
#if STATIC_MESH_CUSTOMIZED_UV_PAIRS > 2
    varyings.texCoords2 = float4(result.customizedUvs[4], result.customizedUvs[5]);
#endif
#if STATIC_MESH_CUSTOMIZED_UV_PAIRS > 3
    varyings.texCoords3 = float4(result.customizedUvs[6], result.customizedUvs[7]);
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 0
    varyings.interpolant0 = result.interpolants[0];
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 1
    varyings.interpolant1 = result.interpolants[1];
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 2
    varyings.interpolant2 = result.interpolants[2];
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 3
    varyings.interpolant3 = result.interpolants[3];
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 4
    varyings.interpolant4 = result.interpolants[4];
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 5
    varyings.interpolant5 = result.interpolants[5];
#endif
#if STATIC_MESH_LIGHTMAP_TEXCOORD
#if VERTEX_INPUT_LIGHTMAP_TEXEL
    const float2 lightmapUv = GetVertexInputLightmapTexel(input, intermediates.instanceIndex);
#else
    const float2 lightmapUv = GetVertexInputLightmapUv(input, intermediates.instanceIndex);
#endif
#if STATIC_MESH_LIGHTMAP_IN_TRANSLUCENCY
    varyings.translucencyVolumeAmbient.w = lightmapUv.x;
    varyings.translucencyVolumeDirectional.w = lightmapUv.y;
#else
    varyings.lightmapUv = lightmapUv;
#endif
#endif
    return varyings;
}

#if STATIC_MESH_LIGHTMAP_TEXCOORD
// atlas 좌표로 바꾼 라이트맵 UV다. VERTEX_INPUT_LIGHTMAP_TEXEL이면 texel 좌표다.
float2 VertexInputGetLightmapUv(VertexInputVaryings varyings) {
#if STATIC_MESH_LIGHTMAP_IN_TRANSLUCENCY
    return float2(varyings.translucencyVolumeAmbient.w, varyings.translucencyVolumeDirectional.w);
#else
    return varyings.lightmapUv;
#endif
}
#endif

#if STATIC_MESH_PREVIOUS_POSITION_SLOT
// 이전 프레임의 카메라 상대 위치(이전 WPO 포함)를 싣고 읽는다.
void VertexInputSetPreviousPosition(inout VertexInputVaryings varyings, float3 previousTranslatedWorldPosition) {
    varyings.previousTranslatedWorldPosition = previousTranslatedWorldPosition;
}

float3 VertexInputGetPreviousPosition(VertexInputVaryings varyings) {
    return varyings.previousTranslatedWorldPosition;
}
#endif

#if VERTEX_INPUT_INTERPOLATES
// 정점 셋의 값을 무게(합 1)로 보간한다. position은 호출자가 채운다.
VertexInputVaryings VertexInputInterpolate(VertexInputVaryings vertices[3], float3 weights) {
    VertexInputVaryings varyings = vertices[0];
#define STATIC_MESH_INTERPOLATE(member)                                                                                \
    varyings.member =                                                                                                  \
        vertices[0].member * weights.x + vertices[1].member * weights.y + vertices[2].member * weights.z
    STATIC_MESH_INTERPOLATE(translatedWorldPosition);
    STATIC_MESH_INTERPOLATE(tangentToWorld0);
    STATIC_MESH_INTERPOLATE(tangentToWorld2);
    STATIC_MESH_INTERPOLATE(vertexColor);
#if STATIC_MESH_LIGHTMAP_TEXCOORD
    STATIC_MESH_INTERPOLATE(lightmapUv);
#endif
#if MATERIAL_USES_WPO
    STATIC_MESH_INTERPOLATE(translatedWorldPositionNoOffsets);
#endif
#if STATIC_MESH_PREVIOUS_POSITION_SLOT
    STATIC_MESH_INTERPOLATE(previousTranslatedWorldPosition);
#endif
#if STATIC_MESH_CUSTOMIZED_UV_PAIRS > 0
    STATIC_MESH_INTERPOLATE(texCoords0);
#endif
#if STATIC_MESH_CUSTOMIZED_UV_PAIRS > 1
    STATIC_MESH_INTERPOLATE(texCoords1);
#endif
#if STATIC_MESH_CUSTOMIZED_UV_PAIRS > 2
    STATIC_MESH_INTERPOLATE(texCoords2);
#endif
#if STATIC_MESH_CUSTOMIZED_UV_PAIRS > 3
    STATIC_MESH_INTERPOLATE(texCoords3);
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 0
    STATIC_MESH_INTERPOLATE(interpolant0);
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 1
    STATIC_MESH_INTERPOLATE(interpolant1);
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 2
    STATIC_MESH_INTERPOLATE(interpolant2);
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 3
    STATIC_MESH_INTERPOLATE(interpolant3);
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 4
    STATIC_MESH_INTERPOLATE(interpolant4);
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 5
    STATIC_MESH_INTERPOLATE(interpolant5);
#endif
#undef STATIC_MESH_INTERPOLATE
    return varyings;
}

// 하드웨어가 보간한 값에 화면 기울기를 더한 이웃 픽셀의 값이다. right가 거짓이면 아래쪽이다. 픽셀 셰이더에서만, 갈래 밖에서
// 부른다. position은 호출자가 채운다.
VertexInputVaryings VertexInputScreenNeighbor(VertexInputVaryings varyings, bool right) {
#define STATIC_MESH_ADD_GRADIENT(member)                                                                               \
    varyings.member += right ? ddx(varyings.member) : ddy(varyings.member)
    STATIC_MESH_ADD_GRADIENT(translatedWorldPosition);
    STATIC_MESH_ADD_GRADIENT(tangentToWorld0);
    STATIC_MESH_ADD_GRADIENT(tangentToWorld2);
    STATIC_MESH_ADD_GRADIENT(vertexColor);
#if STATIC_MESH_LIGHTMAP_TEXCOORD
    STATIC_MESH_ADD_GRADIENT(lightmapUv);
#endif
#if MATERIAL_USES_WPO
    STATIC_MESH_ADD_GRADIENT(translatedWorldPositionNoOffsets);
#endif
#if STATIC_MESH_PREVIOUS_POSITION_SLOT
    STATIC_MESH_ADD_GRADIENT(previousTranslatedWorldPosition);
#endif
#if STATIC_MESH_CUSTOMIZED_UV_PAIRS > 0
    STATIC_MESH_ADD_GRADIENT(texCoords0);
#endif
#if STATIC_MESH_CUSTOMIZED_UV_PAIRS > 1
    STATIC_MESH_ADD_GRADIENT(texCoords1);
#endif
#if STATIC_MESH_CUSTOMIZED_UV_PAIRS > 2
    STATIC_MESH_ADD_GRADIENT(texCoords2);
#endif
#if STATIC_MESH_CUSTOMIZED_UV_PAIRS > 3
    STATIC_MESH_ADD_GRADIENT(texCoords3);
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 0
    STATIC_MESH_ADD_GRADIENT(interpolant0);
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 1
    STATIC_MESH_ADD_GRADIENT(interpolant1);
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 2
    STATIC_MESH_ADD_GRADIENT(interpolant2);
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 3
    STATIC_MESH_ADD_GRADIENT(interpolant3);
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 4
    STATIC_MESH_ADD_GRADIENT(interpolant4);
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 5
    STATIC_MESH_ADD_GRADIENT(interpolant5);
#endif
#undef STATIC_MESH_ADD_GRADIENT
    return varyings;
}
#endif

// 그리는 물체의 GPU Scene 행이다(pass가 varyings.instanceIndex 대신 부른다).
uint VertexInputGetInstanceIndex(VertexInputVaryings varyings) {
#if STATIC_MESH_PARTICLE
    return ParticleGpuSceneRow();
#else
    return varyings.instanceIndex;
#endif
}

// 래스터할 위치와 정점 조명을 구할 위치다(sprite 정점 입력만 다르다 — 53.13절).
float3 VertexInputGetRasterPosition(VertexInputIntermediates intermediates, float3 translatedWorldPosition) {
    return translatedWorldPosition;
}

float3 VertexInputGetVertexLightingPosition(VertexInputVaryings varyings) {
    return varyings.translatedWorldPosition.xyz;
}

// 픽셀 문맥 구조체를 채우고 공급 상태(인스턴스·CustomizedUv)를 둔다(21.6.1절). pixelNormal·
// reflectionVector는 pass가 EvaluateMaterialNormal 뒤에 채운다(21.9절 호출 계약).
MaterialInputs VertexInputGetMaterialInputs(VertexInputVaryings varyings, bool isFrontFace) {
    MaterialPassInstance = LoadVertexInputInstance(VertexInputGetInstanceIndex(varyings));
#if STATIC_MESH_CAN_BEND
    // 거울상으로 시작하는 조각은 앞뒤를 뒤집어 그린다. 양면 머티리얼의 법선 부호가 읽는 표시도 맞춘다(56.5절).
    if (StaticMeshBends(MaterialPassInstance)) {
        if (SplineMeshFacingSign(LoadSplineMesh(MaterialPassInstance, false)) < 0.0) {
            MaterialPassInstance.flags ^= GpuSceneInstanceFlagNegativeDeterminant;
        }
    }
#endif
#if STATIC_MESH_PARTICLE
    LoadMaterialPassParticle(varyings.instanceIndex & ~ParticleMeshNegativeBasisBit);
    MaterialPassLocalToWorldSpace = MaterialPassInstance;
#endif
#if MATERIAL_SUPPLY_INSTANCE_GROUP
    MaterialPassSetInstanceGroup(varyings.instanceIndex);
    MaterialPassLocalToWorldSpace = MaterialPassObject;
#endif
    [unroll] for (uint channel = 0; channel < MATERIAL_MAX_TEXCOORDS; ++channel) {
        MaterialPassTexCoords[channel] = float2(0.0, 0.0);
    }

#if STATIC_MESH_CUSTOMIZED_UV_PAIRS > 0
    MaterialPassTexCoords[0] = varyings.texCoords0.xy;
    MaterialPassTexCoords[1] = varyings.texCoords0.zw;
#endif
#if STATIC_MESH_CUSTOMIZED_UV_PAIRS > 1
    MaterialPassTexCoords[2] = varyings.texCoords1.xy;
    MaterialPassTexCoords[3] = varyings.texCoords1.zw;
#endif
#if STATIC_MESH_CUSTOMIZED_UV_PAIRS > 2
    MaterialPassTexCoords[4] = varyings.texCoords2.xy;
    MaterialPassTexCoords[5] = varyings.texCoords2.zw;
#endif
#if STATIC_MESH_CUSTOMIZED_UV_PAIRS > 3
    MaterialPassTexCoords[6] = varyings.texCoords3.xy;
    MaterialPassTexCoords[7] = varyings.texCoords3.zw;
#endif

    const float3 translated = varyings.translatedWorldPosition.xyz;
#if MATERIAL_USES_WPO
    const float3 translatedNoOffsets = varyings.translatedWorldPositionNoOffsets;
#else
    const float3 translatedNoOffsets = translated;
#endif
#if STATIC_MESH_PARTICLE
    const float tangentSign = (varyings.instanceIndex & ParticleMeshNegativeBasisBit) != 0u ? -1.0 : 1.0;
#else
    const float tangentSign = varyings.tangentToWorld2.w;
#endif

    MaterialInputs inputs = (MaterialInputs)0;
    MATERIAL_PASS_FILL_VIEW_FIELDS(inputs);
    MATERIAL_PASS_FILL_PRIMITIVE_FIELDS(inputs);
#if STATIC_MESH_PARTICLE
    const float4 subUvs =
        MaterialPassParticleMeshSubUvs(float2(varyings.translatedWorldPosition.w, varyings.tangentToWorld2.w));
    MATERIAL_PASS_FILL_PARTICLE_FIELDS(inputs, MaterialPassParticleColorValue(), subUvs);
#endif
    inputs.svPosition = varyings.position;
    inputs.screenPosition = GpuSceneClipPosition(translated);
    // 표면에서 카메라로 향하는 방향이다(UE MaterialTemplate.ush:4702 — 직교면 −viewForward).
    const float3 viewForward =
        float3(translatedWorldToView[0].z, translatedWorldToView[1].z, translatedWorldToView[2].z);
    inputs.cameraVector = MaterialPassIsOrthographicView() ? -viewForward : normalize(-translated);
#if MATERIAL_TWO_SIDED
    inputs.twoSidedSign = MaterialPassTwoSidedSign(isFrontFace);
#else
    inputs.twoSidedSign = 1.0;
#endif
    inputs.vertexColor = varyings.vertexColor;
    inputs.vertexNormal = varyings.tangentToWorld2.xyz;
    inputs.vertexTangent = varyings.tangentToWorld0.xyz;
    inputs.tangentToWorld =
        StaticMeshTangentToWorld(varyings.tangentToWorld0.xyz, varyings.tangentToWorld2.xyz, tangentSign);
    inputs.unMirrored = tangentSign;
    inputs.translatedWorldPosition = translated;
    inputs.worldPosition = MaterialPassDoubleFromParts(cameraPositionHigh, cameraPositionLow + translated);
    inputs.translatedWorldPositionNoShaderOffsets = translatedNoOffsets;
    inputs.worldPositionNoShaderOffsets =
        MaterialPassDoubleFromParts(cameraPositionHigh, cameraPositionLow + translatedNoOffsets);
    // local 위치는 메시 정점의 공간(mesh 입자는 입자), primitive 위치는 물체 공간이다.
    inputs.localPosition = MaterialPassTranslatedWorldPositionToLocal(MaterialPassInstanceSpace, translated);
    inputs.localPositionNoShaderOffsets =
        MaterialPassTranslatedWorldPositionToLocal(MaterialPassInstanceSpace, translatedNoOffsets);
#if STATIC_MESH_PARTICLE
    inputs.primitivePosition = MaterialPassTranslatedWorldPositionToLocal(MaterialPassInstance, translated);
    inputs.primitivePositionNoShaderOffsets =
        MaterialPassTranslatedWorldPositionToLocal(MaterialPassInstance, translatedNoOffsets);
#else
    inputs.primitivePosition = inputs.localPosition;
    inputs.primitivePositionNoShaderOffsets = inputs.localPositionNoShaderOffsets;
#if MATERIAL_SUPPLY_INSTANCE_GROUP
    if (MaterialPassInstance.group != 0u) {
        inputs.primitivePosition = MaterialPassTranslatedWorldPositionToLocal(MaterialPassObject, translated);
        inputs.primitivePositionNoShaderOffsets =
            MaterialPassTranslatedWorldPositionToLocal(MaterialPassObject, translatedNoOffsets);
    }
#endif
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 0
    inputs.interpolants[0] = varyings.interpolant0;
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 1
    inputs.interpolants[1] = varyings.interpolant1;
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 2
    inputs.interpolants[2] = varyings.interpolant2;
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 3
    inputs.interpolants[3] = varyings.interpolant3;
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 4
    inputs.interpolants[4] = varyings.interpolant4;
#endif
#if MATERIAL_NUM_INTERPOLANT_VECTORS > 5
    inputs.interpolants[5] = varyings.interpolant5;
#endif
    return inputs;
}

// 픽셀 노멀에 비친 시선이다(UE ReflectionAboutCustomWorldNormal — MaterialTemplate.ush:4383).
float3 VertexInputReflectionVector(MaterialInputs inputs) {
    return -inputs.cameraVector + inputs.pixelNormal * dot(inputs.pixelNormal, inputs.cameraVector) * 2.0;
}

// 픽셀 노멀과 반사 벡터를 채운다(21.9절 호출 계약 — 노멀 먼저, UE CalcPixelMaterialInputs 순서).
void VertexInputFinishMaterialInputs(inout MaterialInputs inputs) {
    inputs.pixelNormal = EvaluateMaterialNormal(inputs);
    // Lighting Only·Reflections 보기 모드는 머티리얼 법선 대신 정점 법선이다(42.5b절 RN6b — UE 법선 재정의
    // (0, 0, 1, 0): tangent 공간 (0, 0, 1) × 양면 부호를 월드로 바꾼 값 = TangentToWorld[2]).
    if (viewMode == ViewModeLightingOnly || viewMode == ViewModeReflections) {
        inputs.pixelNormal = normalize(inputs.tangentToWorld[2]) * inputs.twoSidedSign;
    }

    inputs.reflectionVector = VertexInputReflectionVector(inputs);
}

#endif
#endif
