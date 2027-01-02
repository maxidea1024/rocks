// 변위 머티리얼이 바탕 삼각형 안의 자리 하나를 미는 식이다(Docs/Design/Polyte 9.2절과 13.4절, UE
// NaniteRasterizationCommon.ush EvaluateDomain). 하드웨어로 그리는 pass와 compute로 그리는 pass가 함께 쓴다.
// MeshPassPolyteTriangle.rsh를 쓸 수 있는 pass에서 include하고, polyteDisplacement도 선언해야 한다.
//
// pass는 자리를 정하는 clip 좌표를 구하는 MESH_PASS_POLYTE_CLIP_POSITION을 먼저 정의할 수 있다(없으면 view의 것). 깊이만
// 다르면 되므로 w만 쓴다.
//
// 사용 예:
//   MeshPassPolyteDomain domain = OpenMeshPassPolyteDomain(instance, row, section, use);
//   domain.vertices[corner] = MeshPassMaterialVertex(input, row);              // 꼭짓점 셋
//   domain.normals[corner] = MeshPassPolyteDomainNormal(domain, input);
//   MaterialInputs inputs;
//   const VertexInputVaryings displaced = MeshPassPolyteDomainVertex(domain, weights, inputs);
#pragma once

#ifndef MESH_PASS_POLYTE_CLIP_POSITION
#define MESH_PASS_POLYTE_CLIP_POSITION(translated) MeshPassClipPosition(translated)
#endif

#include "/Engine/Private/BasePass/MeshPassPolyteTriangle.rsh"
#include "/Engine/Private/Polyte/PolyteDisplacementTable.rsh"
#include "/Engine/Private/Polyte/PolyteTessellation.rsh"

// 바탕 삼각형 하나다.
struct MeshPassPolyteDomain {
    // 꼭짓점 셋의 값(WPO를 더한 것)과, 정규화하지 않은 world 법선이다.
    VertexInputVaryings vertices[3];
    float3 normals[3];
    GpuSceneInstance instance;
    PolyteDisplacementUse use;
    // 인스턴스가 가장 크게 늘이는 축의 배율이다.
    float scale;
    // UV 채널마다 UV 1이 덮는 길이다(MeshPassPolyteUvDensities).
    float4 densities;
};

// 꼭짓점 말고는 모두 채운다.
MeshPassPolyteDomain OpenMeshPassPolyteDomain(GpuSceneInstance instance, uint row, uint section,
                                              PolyteDisplacementUse use) {
    const float3x3 toWorld = GpuSceneLocalToWorldLinear(instance);
    MeshPassPolyteDomain domain = (MeshPassPolyteDomain)0;
    domain.instance = instance;
    domain.use = use;
    domain.scale =
        sqrt(max(dot(toWorld[0], toWorld[0]), max(dot(toWorld[1], toWorld[1]), dot(toWorld[2], toWorld[2]))));
    domain.densities = MeshPassPolyteUvDensities(row, section);
    return domain;
}

// 꼭짓점을 미는 쪽이다. 인스턴스의 배율이 들어 있다.
float3 MeshPassPolyteDomainNormal(MeshPassPolyteDomain domain, VertexInputAttributes input) {
    return mul(MeshPassPolyteLocalNormal(input, domain.instance), GpuSceneLocalToWorldLinear(domain.instance));
}

// UV를 채널마다 shifts만큼 u나 v로 옮긴 이웃 자리의 머티리얼 입력이다.
MaterialInputs MeshPassPolyteDomainInputs(VertexInputVaryings vertex, float4 shifts, bool alongU, uint corner) {
    const float4 first = alongU ? float4(shifts.x, 0.0, shifts.y, 0.0) : float4(0.0, shifts.x, 0.0, shifts.y);
    const float4 second = alongU ? float4(shifts.z, 0.0, shifts.w, 0.0) : float4(0.0, shifts.z, 0.0, shifts.w);
#if STATIC_MESH_CUSTOMIZED_UV_PAIRS > 0
    vertex.texCoords0 += first;
#endif
#if STATIC_MESH_CUSTOMIZED_UV_PAIRS > 1
    vertex.texCoords1 += second;
#endif
    // 노멀맵의 법선은 변위를 정한 뒤에 있으므로 정점 법선을 준다.
    MaterialInputs inputs = VertexInputGetMaterialInputs(vertex, true);
    inputs.pixelNormal = normalize(inputs.vertexNormal);
    inputs.reflectionVector = VertexInputReflectionVector(inputs);
    inputs.derivativeCorner = corner;
    MaterialPassStoreTexCoords(corner);
    return inputs;
}

// 바탕 삼각형에서 weights 자리의 정점 값을 변위만큼 민 것이다. 변을 나눠 갖는 두 삼각형이 같은 자리를 얻도록 모두 두 끝의
// 값과 줄마다의 값으로만 정한다. 텍스처의 mip은 UV 밀도와 깊이로 정하므로(9.2절) 삼각형마다 다르지 않다. inputs는 밀기 전의
// 자리의 머티리얼 입력이고, MaterialNeighborX와 MaterialNeighborY도 채워져 있다.
VertexInputVaryings MeshPassPolyteDomainVertex(MeshPassPolyteDomain domain, float3 weights, out MaterialInputs inputs) {
    VertexInputVaryings vertex = VertexInputInterpolate(domain.vertices, weights);
    const float3 base =
        PolytePatchMix(domain.vertices[0].translatedWorldPosition, domain.vertices[1].translatedWorldPosition,
                       domain.vertices[2].translatedWorldPosition, weights);
    vertex.position = MeshPassClipPosition(base);
    const PolyteDisplacementUse use = domain.use;
    precise const float4 clip = MESH_PASS_POLYTE_CLIP_POSITION(base);
    // 작은 삼각형의 변이 덮는 길이다.
    const float footprint = max(clip.w, use.nearDepth) / max(use.scale * domain.scale, 1.0e-20);
    const float4 densities = domain.densities;
    const float4 shifts = float4(densities.x > 0.0 ? footprint / densities.x : 0.0,
                                 densities.y > 0.0 ? footprint / densities.y : 0.0,
                                 densities.z > 0.0 ? footprint / densities.z : 0.0,
                                 densities.w > 0.0 ? footprint / densities.w : 0.0);
    MaterialNeighborX = MeshPassPolyteDomainInputs(vertex, shifts, true, 1u);
    MaterialNeighborY = MeshPassPolyteDomainInputs(vertex, shifts, false, 2u);
    inputs = MeshPassPolyteDomainInputs(vertex, float4(0.0, 0.0, 0.0, 0.0), true, 0u);
    const float offset = PolyteDisplacementLength(
        use.displacement, EvaluateMaterialDisplacement(inputs),
        PolyteDisplacementFade(use.displacement, clip.w / max(domain.scale, 1.0e-20)), use.isShadow);
    precise const float3 displaced =
        base + PolytePatchMix(domain.normals[0], domain.normals[1], domain.normals[2], weights) * offset;
    vertex.translatedWorldPosition = displaced;
    vertex.position = MeshPassClipPosition(displaced);
    return vertex;
}

// 마스크가 그 자리를 지우는가다. inputs는 MeshPassPolyteDomainVertex가 준 것이다. 미는 머티리얼은 픽셀이 아니라 나눈 꼭짓점마다
// 마스크를 보고, 지운 꼭짓점이 있는 작은 삼각형을 그리지 않는다(13.4.5절, UE EvaluateDomain).
bool IsMeshPassPolyteMasked(MaterialInputs inputs) {
#if MATERIAL_USES_OPACITY_MASK
    VertexInputFinishMaterialInputs(inputs);
    return EvaluateMaterialOpacityMask(inputs) < MATERIAL_OPACITY_MASK_CLIP;
#else
    return false;
#endif
}
