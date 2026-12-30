// skinned 메시 정점 skin 계산이다(Docs/Design/Renderer 38.5a절 RS12a — UE GpuSkinVertexFactory.ush CalcBoneMatrix·
// SkinPosition·SkinTangents). StaticMeshVertexFetch.rsh가 STATIC_MESH_SKINNED일 때 include한다(VertexInputAttributes 뒤).
//
// skin 자료(sceneResources_skinData — RGBA32Float typed buffer)의 인스턴스 레코드: 헤더 float4 하나(정수값 float — 현재
// 본 첫 원소, 이전 본 첫 원소, 본 수, morph 자리)와 본마다 float4 셋(행 벡터 4×3 affine의 열 — RenderBase 결정 R18).
// 그리기는 헤더 위치를 MeshDraw.vertexInputRecord로 받는다.
#pragma once

// 본 하나의 float4 수다.
static const uint SkinBoneElements = 3u;

// 가중 합 본 행렬의 열 셋이다.
struct SkinBlendColumns {
    float4 column0;
    float4 column1;
    float4 column2;
};

float4 SkinDataLoad(uint element) {
    return sceneResources_skinData.Load(int(element));
}

// 영향 하나를 더한 값이다(가중 0도 그대로 곱한다 — FXC가 조건부 inout 쓰기를 미초기화로 본다).
SkinBlendColumns SkinAccumulate(SkinBlendColumns blend, uint first, uint bone, float weight) {
    const uint element = first + bone * SkinBoneElements;
    SkinBlendColumns result;
    result.column0 = blend.column0 + weight * SkinDataLoad(element);
    result.column1 = blend.column1 + weight * SkinDataLoad(element + 1u);
    result.column2 = blend.column2 + weight * SkinDataLoad(element + 2u);
    return result;
}

// 영향 여덟(둘째 벌은 영향 4개 메시면 공용 0 stream — 번호 0·가중 0)의 가중 합이다. previous면 이전
// pose다. 반복문 대신 펼친다(FXC 단일 반복 경고를 피한다 — 엔진 셰이더 -WX).
SkinBlendColumns SkinBlendOf(VertexInputAttributes input, bool previous) {
    const float4 header = SkinDataLoad(MeshDraw.vertexInputRecord);
    const uint first = uint(previous ? header.y : header.x);
    SkinBlendColumns blend;
    blend.column0 = float4(0.0, 0.0, 0.0, 0.0);
    blend.column1 = float4(0.0, 0.0, 0.0, 0.0);
    blend.column2 = float4(0.0, 0.0, 0.0, 0.0);
    blend = SkinAccumulate(blend, first, input.boneIndices.x, input.boneWeights.x);
    blend = SkinAccumulate(blend, first, input.boneIndices.y, input.boneWeights.y);
    blend = SkinAccumulate(blend, first, input.boneIndices.z, input.boneWeights.z);
    blend = SkinAccumulate(blend, first, input.boneIndices.w, input.boneWeights.w);
    blend = SkinAccumulate(blend, first, input.boneIndicesExtra.x, input.boneWeightsExtra.x);
    blend = SkinAccumulate(blend, first, input.boneIndicesExtra.y, input.boneWeightsExtra.y);
    blend = SkinAccumulate(blend, first, input.boneIndicesExtra.z, input.boneWeightsExtra.z);
    blend = SkinAccumulate(blend, first, input.boneIndicesExtra.w, input.boneWeightsExtra.w);
    return blend;
}

#if STATIC_MESH_MORPH
// 정점 하나의 morph 변화량 uint 수다(Renderer SkinRecords.h MorphDeltaUintsPerVertex — 위치 xyz·0, 법선 xyz·0).
static const uint MorphDeltaUintsPerVertex = 8u;

// morph 변화량 합이다(38.5c절 RS12c).
struct MorphDelta {
    float3 position;
    float3 normal;
};

float3 MorphDeltaLoad3(uint element) {
    return asfloat(uint3(sceneResources_morphDeltas.Load(int(element)),
                         sceneResources_morphDeltas.Load(int(element + 1u)),
                         sceneResources_morphDeltas.Load(int(element + 2u))));
}

// 이 정점의 변화량이다(previous면 이전). 레코드 헤더 w가 음수면(가중치가 모두 0) 0이다. morph 헤더(정수값
// float)는 현재 변화량 첫 uint 원소, 이전 변화량 첫 uint 원소, 정점 수다.
MorphDelta MorphDeltaOf(VertexInputAttributes input, bool previous) {
    const float4 header = SkinDataLoad(MeshDraw.vertexInputRecord);
    const float4 morph = SkinDataLoad(uint(max(header.w, 0.0)));
    const uint base = uint(previous ? morph.y : morph.x) + input.vertexId * MorphDeltaUintsPerVertex;
    const float scale = header.w >= 0.0 ? 1.0 : 0.0;
    MorphDelta delta;
    delta.position = MorphDeltaLoad3(base) * scale;
    delta.normal = MorphDeltaLoad3(base + 4u) * scale;
    return delta;
}
#endif

#if STATIC_MESH_CLOTH
// 천 결과 정점 하나의 quad 수(현재 — 위치·기저)와 quad 하나의 uint 수다(Renderer ClothRecords.h).
static const uint ClothVertexCurrentQuads = 3u;
static const uint ClothVertexQuadUints = 4u;

float4 ClothVertexLoad4(uint quad) {
    const uint element = quad * ClothVertexQuadUints;
    return asfloat(uint4(sceneResources_clothVertices.Load(int(element)),
                         sceneResources_clothVertices.Load(int(element + 1u)),
                         sceneResources_clothVertices.Load(int(element + 2u)),
                         sceneResources_clothVertices.Load(int(element + 3u))));
}

// 이 정점의 천 결과 첫 quad다(38.5e절 RS12e). 레코드 묶음 헤더 w가 천 헤더(정수값 float — 현재 첫 quad, 이전 첫
// quad, 섹션 첫 정점, 이전 stride quad 수)를 가리킨다. w가 음수면(그 섹션 천 결과 없음 — skin만) 0번 quad를
// 읽고(천 결과 buffer는 늘 quad 셋 이상 — 범위 밖 읽기 없음) has가 거짓이다. 호출자는 곱하지 않고 고른다(버린
// 작업의 초기화 안 된 값이 NaN이어도 섞이지 않는다).
uint ClothVertexQuadOf(VertexInputAttributes input, bool previous, out bool has) {
    const float4 header = SkinDataLoad(MeshDraw.vertexInputRecord);
    const float4 cloth = SkinDataLoad(uint(max(header.w, 0.0)));
    const uint local = input.vertexId - uint(cloth.z);
    const uint quad = previous ? uint(cloth.y) + local * uint(cloth.w) : uint(cloth.x) + local * ClothVertexCurrentQuads;
    has = header.w >= 0.0;
    return has ? quad : 0u;
}

// 천 점 P′(local)과 섞기 무게 w_t다(previous면 이전 — 움직이지 않은 천은 이전 = 현재). w_t가 0이면 skin만이다.
float4 ClothPositionOf(VertexInputAttributes input, bool previous) {
    bool has = false;
    const uint quad = ClothVertexQuadOf(input, previous, has);
    const float4 value = ClothVertexLoad4(quad);
    return has ? value : float4(0.0, 0.0, 0.0, 0.0);
}

// 천 기저(local — 정규화하지 않음)와 섞기 무게다.
struct ClothBasis {
    float3 tangentX;
    float3 tangentZ;
    float weight;
};

ClothBasis ClothBasisOf(VertexInputAttributes input) {
    bool has = false;
    const uint quad = ClothVertexQuadOf(input, false, has);
    const float3 zero = float3(0.0, 0.0, 0.0);
    const float weight = ClothVertexLoad4(quad).w;
    const float3 tangentX = ClothVertexLoad4(quad + 1u).xyz;
    const float3 tangentZ = ClothVertexLoad4(quad + 2u).xyz;
    ClothBasis basis;
    basis.weight = has ? weight : 0.0;
    basis.tangentX = has ? tangentX : zero;
    basis.tangentZ = has ? tangentZ : zero;
    return basis;
}
#endif

float3 SkinApplyPosition(SkinBlendColumns blend, float3 position) {
    const float4 homogeneous = float4(position, 1.0);
    return float3(dot(homogeneous, blend.column0), dot(homogeneous, blend.column1), dot(homogeneous, blend.column2));
}

float3 SkinApplyVector(SkinBlendColumns blend, float3 value) {
    return float3(dot(value, blend.column0.xyz), dot(value, blend.column1.xyz), dot(value, blend.column2.xyz));
}
