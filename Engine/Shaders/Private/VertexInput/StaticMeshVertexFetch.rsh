// 정적 메시 정점 속성 읽기다(Docs/Design/Renderer 21.5절). 정점 입력 타입 StaticMesh의 원문
// StaticMeshVertexInput.rsh가 include한다. 머티리얼 원문을 include하지 않는다(위치 전용 엔진 타입도 쓴다).
//
// location 표(고정, 21.5절): 0 위치 float3, 1 tangent(w = 1), 2 법선(w = 쌍법선 부호), 3–6 UV 쌍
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
#pragma once

#ifndef STATIC_MESH_SKINNED
#define STATIC_MESH_SKINNED 0
#endif

#ifndef STATIC_MESH_MORPH
#define STATIC_MESH_MORPH 0
#endif

#if STATIC_MESH_MORPH && !STATIC_MESH_SKINNED
#error "STATIC_MESH_MORPH needs STATIC_MESH_SKINNED"
#endif

#include "/Engine/Private/Scene/GpuSceneRead.rsh"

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
#if STATIC_MESH_MORPH
    // 정점 번호다(그리기는 base vertex 0 — index 값이 곧 morph 변화량의 정점 번호다).
    uint vertexId : SV_VertexID;
#endif
};

#if STATIC_MESH_SKINNED
#include "/Engine/Private/VertexInput/SkinnedMeshSkinning.rsh"
#endif

// local 위치(cm)다(skinned는 현재 pose로 skin한 값).
float3 GetVertexInputLocalPosition(VertexInputAttributes input) {
#if STATIC_MESH_MORPH
    return SkinApplyPosition(SkinBlendOf(input, false), input.position + MorphDeltaOf(input, false).position);
#elif STATIC_MESH_SKINNED
    return SkinApplyPosition(SkinBlendOf(input, false), input.position);
#else
    return input.position;
#endif
}

// 이전 프레임 local 위치다(velocity — skinned는 이전 pose, 정적 메시는 위치 그대로).
float3 GetVertexInputPreviousLocalPosition(VertexInputAttributes input) {
#if STATIC_MESH_MORPH
    return SkinApplyPosition(SkinBlendOf(input, true), input.position + MorphDeltaOf(input, true).position);
#elif STATIC_MESH_SKINNED
    return SkinApplyPosition(SkinBlendOf(input, true), input.position);
#else
    return input.position;
#endif
}

#if !STATIC_MESH_POSITION_ONLY
// UV 채널 channel이다. 메시 UV 수(MeshDraw.texCoordCount)로 clamp해 메시보다 많은 채널을 읽으면
// 마지막 채널을 준다(UE LocalVertexFactory.ush:731–758). UV가 없으면 공용 기본 stream(0)이다.
float2 GetVertexInputTexCoord(VertexInputAttributes input, uint channel) {
#if STATIC_MESH_TEXCOORD_PAIRS == 0
    return float2(0.0, 0.0);
#else
    const uint clamped = min(channel, max(MeshDraw.texCoordCount, 1u) - 1u);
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

StaticMeshTangentBasis GetVertexInputTangentBasis(VertexInputAttributes input, float3x3 localToWorld3x3,
                                                  float determinantSign) {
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
    skinned.tangent = mul(normalize(SkinApplyVector(blend, localTangent)), skinnedNoScale);
    skinned.normal = mul(normalize(SkinApplyVector(blend, localNormal)), skinnedNoScale);
    skinned.sign = tangentSign * determinantSign;
    return skinned;
#else
    const float3 bitangent = cross(input.normal.xyz, input.tangent.xyz) * tangentSign;
    const float3 tangent = cross(bitangent, input.normal.xyz) * tangentSign;
    const float3x3 noScale = GpuSceneLocalToWorldNoScale(localToWorld3x3);
    StaticMeshTangentBasis basis;
    basis.tangent = mul(tangent, noScale);
    basis.normal = mul(input.normal.xyz, noScale);
    basis.sign = tangentSign * determinantSign;
    return basis;
#endif
}

// [T′, B′, N′] 행렬이다. B′ = cross(N′, T′) × 부호(UE AssembleTangentToWorld).
float3x3 StaticMeshTangentToWorld(float3 tangent, float3 normal, float sign) {
    return float3x3(tangent, cross(normal, tangent) * sign, normal);
}
#endif
