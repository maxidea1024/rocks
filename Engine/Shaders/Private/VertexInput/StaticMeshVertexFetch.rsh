// 정적 메시 정점 속성 읽기다(Docs/Design/Renderer 21.5절). 정점 입력 타입 StaticMesh의 원문
// StaticMeshVertexInput.rsh가 include한다. 머티리얼 원문을 include하지 않는다(위치 전용 엔진 타입도 쓴다).
//
// location 테이블(고정, 21.5절): 0 위치 float3, 1 tangent(w = 1), 2 법선(w = 쌍법선 부호), 3–6 UV 쌍
// 0–3(채널 2k·2k+1), 7 정점 색. 장치 정점 배치는 Renderer가 메시마다 만들고(빈 UV·색은 공용 기본
// stream), 형식 변형(Snorm 폭·Half·Float)은 배치가 흡수해 셰이더 입력은 모두 float다.
//
// include 전에 정의해야 한다:
//   STATIC_MESH_POSITION_ONLY  1이면 location 0만 선언한다(위치 전용 depth·velocity).
//   STATIC_MESH_TEXCOORD_PAIRS 선언할 UV 쌍 수(0–4, 위치 전용이 아닐 때).
// 선택:
//   STATIC_MESH_SKINNED        1이면 영향 번호·가중치(location 8–11)를 더하고 위치·기저를 skin한다(SkinnedMesh —
//                              38.5a절 RS12a, 위치 전용 갈래 포함).
//   STATIC_MESH_MORPH          1이면(SKINNED와 함께) 정점 번호를 더하고 skin 전에 morph 변화량을 더한다
//                              (SkinnedMeshMorph — 38.5c절 RS12c).
//   STATIC_MESH_LIGHTMAP_TEXCOORD  1이면 라이트맵 UV 채널이 든 UV 쌍(location 12)을 더 읽는다(30.6.3절 RS7e1).
//   STATIC_MESH_CLOTH          1이면(SKINNED와 함께, MORPH 없이) 정점 번호를 더하고 skin 결과를 천 결과와 섞는다
//                              (SkinnedMeshCloth — 38.5e절 RS12e).
//   STATIC_MESH_POLYTE         1이면 픽셀 셰이더가 page에서 푼 정점을 넣는다(Polyte — Docs/Design/Polyte 6.2.3절).
//                              instance 번호는 GPU Scene 행 그대로다. 스플라인 메시의 행이면 곡선을 따라
//                              휜다(56.10.4절).
//   STATIC_MESH_SPLINE         1이면 위치와 기저를 곡선을 따라 휜다(SplineMesh — 56.5절).
//   STATIC_MESH_TARGET_QUAD    1이면 render target을 덮는 사각형이다(RenderTargetQuad — Docs/Design/
//                              RenderTargetTexture 7.3절). 정점은 pass가 만들고 물체 행은 셰이더가 만든다.
//   VERTEX_INPUT_DIRECT_INSTANCE  1이면 CS가 정점과 GPU Scene 행을 넣는다(RayTracing/RayVertexDeform.rsf).
#pragma once

#ifndef STATIC_MESH_SKINNED
#define STATIC_MESH_SKINNED 0
#endif

#ifndef STATIC_MESH_MORPH
#define STATIC_MESH_MORPH 0
#endif

#ifndef STATIC_MESH_CLOTH
#define STATIC_MESH_CLOTH 0
#endif

#ifndef STATIC_MESH_LIGHTMAP_TEXCOORD
#define STATIC_MESH_LIGHTMAP_TEXCOORD 0
#endif

#if STATIC_MESH_LIGHTMAP_TEXCOORD && STATIC_MESH_SKINNED
#error "STATIC_MESH_LIGHTMAP_TEXCOORD needs the StaticMesh vertex input"
#endif

#ifndef STATIC_MESH_POLYTE
#define STATIC_MESH_POLYTE 0
#endif

#ifndef STATIC_MESH_SPLINE
#define STATIC_MESH_SPLINE 0
#endif

#ifndef STATIC_MESH_TARGET_QUAD
#define STATIC_MESH_TARGET_QUAD 0
#endif

#ifndef VERTEX_INPUT_DIRECT_INSTANCE
#define VERTEX_INPUT_DIRECT_INSTANCE 0
#endif

#if STATIC_MESH_SPLINE && STATIC_MESH_SKINNED
#error "STATIC_MESH_SPLINE cannot be combined with STATIC_MESH_SKINNED"
#endif

#if STATIC_MESH_MORPH && !STATIC_MESH_SKINNED
#error "STATIC_MESH_MORPH needs STATIC_MESH_SKINNED"
#endif

#if STATIC_MESH_CLOTH && !STATIC_MESH_SKINNED
#error "STATIC_MESH_CLOTH needs STATIC_MESH_SKINNED"
#endif

// 천 섹션에는 morph를 적용하지 않는다(UE bSectionUsingMorph에 !bSectionUsingCloth).
#if STATIC_MESH_CLOTH && STATIC_MESH_MORPH
#error "STATIC_MESH_CLOTH cannot be combined with STATIC_MESH_MORPH"
#endif

// 인스턴스 묶음을 받는 정점 입력인가다(Renderer 55.4절). skin한 메시, 스플라인 메시, 입자, render target 사각형은 받지
// 않는다.
#if STATIC_MESH_SKINNED || STATIC_MESH_SPLINE || STATIC_MESH_TARGET_QUAD ||                                            \
    (defined(STATIC_MESH_PARTICLE) && STATIC_MESH_PARTICLE)
#define STATIC_MESH_INSTANCE_GROUP 0
#else
#define STATIC_MESH_INSTANCE_GROUP 1
#endif

#include "/Engine/Private/Scene/GpuSceneRead.rsh"
#if STATIC_MESH_INSTANCE_GROUP
#include "/Engine/Private/Scene/InstanceGroupRead.rsh"
#endif
#if STATIC_MESH_TARGET_QUAD
#include "/Engine/Private/VertexInput/RenderTargetQuad.rsh"
#endif

#if !defined(STATIC_MESH_POSITION_ONLY)
#error "STATIC_MESH_POSITION_ONLY must be defined before including the StaticMesh vertex input"
#endif

#if !STATIC_MESH_POSITION_ONLY
#if !defined(STATIC_MESH_TEXCOORD_PAIRS)
#error "STATIC_MESH_TEXCOORD_PAIRS must be defined before including the StaticMesh vertex input"
#endif
#if STATIC_MESH_TEXCOORD_PAIRS < 0 || STATIC_MESH_TEXCOORD_PAIRS > 4
#error "STATIC_MESH_TEXCOORD_PAIRS must be between 0 and 4"
#endif
#endif

struct VertexInputAttributes {
    float3 position : ATTRIBUTE0;
#if STATIC_MESH_POLYTE
    // 지난 pose의 위치다. 정적 메시면 position과 같다. position은 이번 pose의 것이다.
    float3 previousPosition;
#endif
#if !STATIC_MESH_POSITION_ONLY
    float4 tangent : ATTRIBUTE1;
    float4 normal : ATTRIBUTE2;
#if STATIC_MESH_TEXCOORD_PAIRS > 0
    float4 texCoords0 : ATTRIBUTE3;
#endif
#if STATIC_MESH_TEXCOORD_PAIRS > 1
    float4 texCoords1 : ATTRIBUTE4;
#endif
#if STATIC_MESH_TEXCOORD_PAIRS > 2
    float4 texCoords2 : ATTRIBUTE5;
#endif
#if STATIC_MESH_TEXCOORD_PAIRS > 3
    float4 texCoords3 : ATTRIBUTE6;
#endif
    float4 color : ATTRIBUTE7;
#endif
#if STATIC_MESH_SKINNED
    // 영향 번호(LOD bone map 위치)·가중치(합 1 — Unorm)와 둘째 벌(영향 8개, 4개 메시는 공용 0 stream)이다.
    uint4 boneIndices : ATTRIBUTE8;
    float4 boneWeights : ATTRIBUTE9;
    uint4 boneIndicesExtra : ATTRIBUTE10;
    float4 boneWeightsExtra : ATTRIBUTE11;
#endif
#if STATIC_MESH_LIGHTMAP_TEXCOORD
    // 라이트맵 UV 채널이 든 UV 쌍이다. 정점 배치가 그 쌍의 stream을 가리킨다(C++ MaterialLightmapTexCoordLocation).
    float4 lightmapTexCoordPair : ATTRIBUTE12;
#endif
#if STATIC_MESH_MORPH || STATIC_MESH_CLOTH
    // 정점 번호다(그리기는 base vertex 0 — index 값이 곧 morph 변화량·천 결과의 정점 번호다).
    uint vertexId : SV_VertexID;
#endif
};

#if STATIC_MESH_SKINNED
#include "/Engine/Private/VertexInput/SkinnedMeshSkinning.rsh"
#endif
#if STATIC_MESH_SPLINE || STATIC_MESH_POLYTE
#define STATIC_MESH_CAN_BEND 1
#include "/Engine/Private/VertexInput/SplineMeshDeform.rsh"

// 이 행을 곡선을 따라 휘는가다. SplineMesh 정점 입력으로 그리는 행은 모두 값이 있다.
bool StaticMeshBends(GpuSceneInstance instance) {
#if STATIC_MESH_SPLINE
    return true;
#else
    return instance.spline != 0u;
#endif
}
#else
#define STATIC_MESH_CAN_BEND 0
#endif

// 그리기 instance의 GPU Scene 행이다(Renderer 45.2.9절 — 정점 입력 계약: 메시는 instance 번호 목록,
// 지형은 레코드에서 읽는다).
uint GetVertexInputInstanceIndex(uint instanceId) {
#if STATIC_MESH_TARGET_QUAD
    return 0u;
#elif STATIC_MESH_POLYTE || VERTEX_INPUT_DIRECT_INSTANCE
    return instanceId;
#else
    return GpuSceneInstanceIndex(instanceId);
#endif
}

// 그리는 물체의 값이다. render target 사각형은 GPU Scene에 없다.
GpuSceneInstance LoadVertexInputInstance(uint instanceIndex) {
#if STATIC_MESH_TARGET_QUAD
    return RenderTargetQuadInstance();
#else
    return LoadGpuSceneInstance(instanceIndex);
#endif
}

// 정점 셰이더가 거리로 버릴 때 보는 값이다(InstanceDrawDistance.rsh). Polyte는 인스턴스 cull이 이미 버렸다.
float4 VertexInputDrawLimits(GpuSceneInstance instance) {
#if STATIC_MESH_INSTANCE_GROUP && !STATIC_MESH_POLYTE
    return InstanceGroupDrawLimits(instance);
#else
    return float4(0.0, 0.0, 0.0, 0.0);
#endif
}

// local 위치(cm)다(skinned는 현재 pose로 skin한 값, 스플라인 메시는 휜 값). instance는 그리는 물체의 GPU Scene 항목이다.
float3 GetVertexInputLocalPosition(VertexInputAttributes input, GpuSceneInstance instance) {
#if STATIC_MESH_MORPH
    return SkinApplyPosition(SkinBlendOf(input, false), input.position + MorphDeltaOf(input, false).position);
#elif STATIC_MESH_CLOTH
    const float4 cloth = ClothPositionOf(input, false);
    return lerp(SkinApplyPosition(SkinBlendOf(input, false), input.position), cloth.xyz, cloth.w);
#elif STATIC_MESH_SKINNED
    return SkinApplyPosition(SkinBlendOf(input, false), input.position);
#else
    float3 local = input.position;
#if STATIC_MESH_CAN_BEND
    if (StaticMeshBends(instance)) {
        local = SplineMeshDeformPoint(LoadSplineMesh(instance, false), local);
    }
#endif
    return local;
#endif
}

// 이전 프레임 local 위치다(velocity — skinned는 이전 pose, 스플라인 메시는 이전 곡선, 정적 메시는 위치 그대로).
float3 GetVertexInputPreviousLocalPosition(VertexInputAttributes input, GpuSceneInstance instance) {
#if STATIC_MESH_MORPH
    return SkinApplyPosition(SkinBlendOf(input, true), input.position + MorphDeltaOf(input, true).position);
#elif STATIC_MESH_CLOTH
    // 이전 천 결과는 이전 시뮬레이션 값·이전 clothToLocal과 지금 섞기 무게·world scale로 CS가 계산했다(UE).
    const float4 cloth = ClothPositionOf(input, true);
    return lerp(SkinApplyPosition(SkinBlendOf(input, true), input.position), cloth.xyz, cloth.w);
#elif STATIC_MESH_SKINNED
    return SkinApplyPosition(SkinBlendOf(input, true), input.position);
#else
#if STATIC_MESH_POLYTE
    float3 local = input.previousPosition;
#else
    float3 local = input.position;
#endif
#if STATIC_MESH_CAN_BEND
    if (StaticMeshBends(instance)) {
        local = SplineMeshDeformPoint(LoadSplineMesh(instance, true), local);
    }
#endif
    return local;
#endif
}

#if STATIC_MESH_LIGHTMAP_TEXCOORD
// 메시의 라이트맵 UV다. 쌍 안의 채널은 채널 번호의 홀짝으로 고른다.
float2 GetVertexInputLightmapMeshUv(VertexInputAttributes input, uint texCoordIndex) {
    return (texCoordIndex & 1u) != 0u ? input.lightmapTexCoordPair.zw : input.lightmapTexCoordPair.xy;
}

// 라이트맵의 texel 좌표다(Ignis 14.19.3절). 라이트맵을 받지 않는 물체는 (0, 0)이다.
float2 GetVertexInputLightmapTexel(VertexInputAttributes input, uint instanceIndex) {
    const GpuSceneLightmapTexels texels = LoadGpuSceneLightmapTexels(instanceIndex);
    return GetVertexInputLightmapMeshUv(input, texels.texCoordIndex) * texels.scaleBias.xy + texels.scaleBias.zw;
}
#endif

#if !STATIC_MESH_POSITION_ONLY
// UV 채널 channel이다. 메시 UV 수(MeshDraw.texCoordCount)로 clamp해 메시보다 많은 채널을 읽으면
// 마지막 채널을 준다(UE LocalVertexFactory.ush:731–758). UV가 없으면 공용 기본 stream(0)이다.
float2 GetVertexInputTexCoord(VertexInputAttributes input, uint channel) {
#if STATIC_MESH_TEXCOORD_PAIRS == 0
    return float2(0.0, 0.0);
#else
#if STATIC_MESH_POLYTE || STATIC_MESH_TARGET_QUAD
    // 메시의 UV 수로 막는 일은 Polyte는 page를 풀 때 했고(LoadPolyteUv), 사각형은 모든 채널이 있다.
    const uint clamped = channel;
#else
    const uint clamped = min(channel, max(MeshDraw.texCoordCount, 1u) - 1u);
#endif
    float4 pair = input.texCoords0;
#if STATIC_MESH_TEXCOORD_PAIRS > 1
    pair = clamped >= 2u ? input.texCoords1 : pair;
#endif
#if STATIC_MESH_TEXCOORD_PAIRS > 2
    pair = clamped >= 4u ? input.texCoords2 : pair;
#endif
#if STATIC_MESH_TEXCOORD_PAIRS > 3
    pair = clamped >= 6u ? input.texCoords3 : pair;
#endif
    return (clamped & 1u) != 0u ? pair.zw : pair.xy;
#endif
}

#if STATIC_MESH_LIGHTMAP_TEXCOORD
// 인스턴스의 atlas 좌표로 바꾼 라이트맵 UV다.
float2 GetVertexInputLightmapUv(VertexInputAttributes input, uint instanceIndex) {
    const float2 uv = GetVertexInputLightmapMeshUv(input, GpuSceneLightmapTexCoordIndex(instanceIndex));
    const float4 scaleBias = LoadGpuSceneLightmap(instanceIndex).coordinateScaleBias;
    return uv * scaleBias.xy + scaleBias.zw;
}
#endif

// 정점 색(선형)이다.
float4 GetVertexInputColor(VertexInputAttributes input) {
    return input.color;
}

// world tangent 기저다(21.5절 — UE와 같다). local에서 쌍법선 B = cross(N, T)·부호를 만들고 T를
// cross(B, N)·부호로 다시 구해 직교화한 뒤(UE CalcTangentToLocal — LocalVertexFactory.ush:836–845, 양자화
// 오차 보정), scale을 뺀 local → world 행렬로 바꾼다(UE CalcTangentToWorldNoScale). 부호는 쌍법선 부호 ×
// 행렬식 부호다(UE TangentToWorldSign — :974).
struct StaticMeshTangentBasis {
    // T′(world)
    float3 tangent;
    // N′(world)
    float3 normal;
    // 쌍법선 부호 × 행렬식 부호(UE TangentToWorldSign·UnMirrored)
    float sign;
};

StaticMeshTangentBasis GetVertexInputTangentBasis(VertexInputAttributes input, GpuSceneInstance instance,
                                                  float3x3 localToWorld3x3, float determinantSign) {
    const float tangentSign = input.normal.w;
#if STATIC_MESH_SKINNED
    // skin한 T·N을 정규화한다(UE SkinTangents — 재직교화 없음).
    const SkinBlendColumns blend = SkinBlendOf(input, false);
    const float3x3 skinnedNoScale = GpuSceneLocalToWorldNoScale(localToWorld3x3);
#if STATIC_MESH_MORPH
    // morph 법선 = normalize(N + dN), tangent는 새 법선에 직교화한다(UE GpuSkinVertexFactory.ush:742–747).
    const float3 localNormal = normalize(input.normal.xyz + MorphDeltaOf(input, false).normal);
    const float3 localTangent =
        normalize(input.tangent.xyz - dot(input.tangent.xyz, localNormal) * localNormal);
#else
    const float3 localNormal = input.normal.xyz;
    const float3 localTangent = input.tangent.xyz;
#endif
    StaticMeshTangentBasis skinned;
#if STATIC_MESH_CLOTH
    // 천 기저(X_c·Z_c — 정규화하지 않음)와 skin 기저를 섞기 무게로 섞는다(UE SkinTangents 끝 — ClothTangent ×
    // w + TangentToLocal × (1 − w), 다시 정규화하지 않음).
    const ClothBasis cloth = ClothBasisOf(input);
    const float keep = 1.0 - cloth.weight;
    skinned.tangent =
        mul(cloth.tangentX * cloth.weight + normalize(SkinApplyVector(blend, localTangent)) * keep, skinnedNoScale);
    skinned.normal =
        mul(cloth.tangentZ * cloth.weight + normalize(SkinApplyVector(blend, localNormal)) * keep, skinnedNoScale);
#else
    skinned.tangent = mul(normalize(SkinApplyVector(blend, localTangent)), skinnedNoScale);
    skinned.normal = mul(normalize(SkinApplyVector(blend, localNormal)), skinnedNoScale);
#endif
    skinned.sign = tangentSign * determinantSign;
    return skinned;
#else
    float3 localNormal = input.normal.xyz;
    float3 localTangent = input.tangent.xyz;
    float mirrorSign = 1.0;
#if STATIC_MESH_CAN_BEND
    if (StaticMeshBends(instance)) {
        // 휜 자리가 거울상이면 쌍법선도 뒤집힌다(EngineRuntime ERD262).
        const SplineMeshValues spline = LoadSplineMesh(instance, false);
        const float ratio = SplineMeshRatio(spline, SplineMeshAxisValue(input.position, spline.axis));
        const SplineMeshSlice slice = SplineMeshSliceAt(spline, ratio);
        localNormal = SplineMeshDeformDirection(spline, slice, localNormal);
        localTangent = SplineMeshDeformDirection(spline, slice, localTangent);
        mirrorSign = SplineMeshMirrorSign(spline, ratio);
    }
#endif
    const float3 bitangent = cross(localNormal, localTangent) * tangentSign;
    const float3 tangent = cross(bitangent, localNormal) * tangentSign;
    const float3x3 noScale = GpuSceneLocalToWorldNoScale(localToWorld3x3);
    StaticMeshTangentBasis basis;
    basis.tangent = mul(tangent, noScale);
    basis.normal = mul(localNormal, noScale);
    basis.sign = tangentSign * determinantSign * mirrorSign;
    return basis;
#endif
}

// [T′, B′, N′] 행렬이다. B′ = cross(N′, T′) × 부호(UE AssembleTangentToWorld).
float3x3 StaticMeshTangentToWorld(float3 tangent, float3 normal, float sign) {
    return float3x3(tangent, cross(normal, tangent) * sign, normal);
}
#endif
