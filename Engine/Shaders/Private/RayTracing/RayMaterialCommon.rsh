// 삼각형 위의 한 자리에서 머티리얼을 평가하는 CS의 공용 부분이다(Docs/Design/RayScene 8.2.3·8.3.3절). 래스터의 정점
// 셰이더와 같은 함수로 구한 세 정점의 값을 무게로 보간하고, 텍스처의 기울기는 이웃 자리 둘에서 구한다(MaterialSystem
// 7.9절). 머티리얼 CS가 가장 먼저 include한다.
//
// 사용 예:
//   #include "/Engine/Private/RayTracing/RayMaterialCommon.rsh"
//   RayMaterialPlaces places;
//   places.here = RayMaterialVaryings(corners, center, place);
//   places.right = RayMaterialVaryings(corners, right, place + float2(1.0, 0.0));
//   places.below = RayMaterialVaryings(corners, below, place + float2(0.0, 1.0));
//   PrepareRayMaterialPlaces(places);
//   MaterialNeighborX = RayMaterialInputs(places.right, 1u, true);
//   MaterialNeighborY = RayMaterialInputs(places.below, 2u, true);
//   MaterialInputs inputs = RayMaterialInputs(places.here, 0u, true);
//   FinishRayMaterialInputs(inputs);
#pragma once

#define RENDER_PATH_DEFERRED 0
#define RENDER_PATH_FORWARD_PLUS 0
#define VERTEX_INPUT_DIRECT_INSTANCE 1
#define VERTEX_INPUT_INTERPOLATES 1
#define MATERIAL_PASS_OBJECT_FACING 1
#include "/Engine/Private/RayTracing/RayMaterialDerivatives.rsh"
// 지형이 화면의 LOD에 더하는 값이다. main이 레코드에서 채운다.
static float RayTerrainLodBias = 0.0;
#define TERRAIN_SECTION_LOD_BIAS RayTerrainLodBias
#include "/Engine/Private/BasePass/MeshPassCommon.rsh"
#include "/Engine/Private/Common/ComputeDispatch.rsh"

// index 버퍼의 값이다. indexBytes는 2 또는 4다.
uint LoadRayMeshIndex(uint firstByte, uint indexBytes, uint number) {
    const uint address = firstByte + number * indexBytes;
    const uint word = rayDeformIndices.Load(address & ~3u);
    return indexBytes == 4u ? word : (word >> ((address & 2u) * 8u)) & 0xFFFFu;
}

// 무게 자리의 정점 값이다. barycentrics는 정점 1과 2의 무게이고, place는 화면 자리를 읽는 노드가 받을 값이다.
VertexInputVaryings RayMaterialVaryings(VertexInputVaryings corners[3], float2 barycentrics, float2 place) {
    const float3 weights = float3(1.0 - barycentrics.x - barycentrics.y, barycentrics);
    VertexInputVaryings varyings = VertexInputInterpolate(corners, weights);
    const float4 clipPosition =
        corners[0].position * weights.x + corners[1].position * weights.y + corners[2].position * weights.z;
    varyings.position = float4(place + 0.5, clipPosition.z / clipPosition.w, clipPosition.w);
    return varyings;
}

// 평가할 자리와 텍스처의 기울기를 구할 이웃 둘이다.
struct RayMaterialPlaces {
    VertexInputVaryings here;
    VertexInputVaryings right;
    VertexInputVaryings below;
};

// 세 자리의 머티리얼 입력을 만들기 전에 부른다. 정점 입력이 직접 읽는 텍스처(지형의 법선)의 기울기를 정한다.
void PrepareRayMaterialPlaces(RayMaterialPlaces places) {
#if VERTEX_INPUT_TERRAIN
    const float2 here = places.here.weightHeightTexCoords.zw;
    TerrainNormalGradient =
        float4(places.right.weightHeightTexCoords.zw - here, places.below.weightHeightTexCoords.zw - here);
#endif
}

// corner는 0 = 이 자리, 1과 2 = 이웃이다.
MaterialInputs RayMaterialInputs(VertexInputVaryings varyings, uint corner, bool isFrontFace) {
    MaterialInputs inputs = VertexInputGetMaterialInputs(varyings, isFrontFace);
    inputs.derivativeCorner = corner;
    MaterialPassStoreTexCoords(corner);
    return inputs;
}

// 이웃의 법선이다. 노멀맵을 다시 읽지 않고 정점 법선이 달라진 만큼을 더한다(MeshPassPolyte.rsh와 같다).
void FinishRayMaterialNeighbor(inout MaterialInputs neighbor, MaterialInputs inputs) {
    neighbor.pixelNormal =
        normalize(inputs.pixelNormal + (neighbor.vertexNormal - inputs.vertexNormal) * inputs.twoSidedSign);
    neighbor.reflectionVector = VertexInputReflectionVector(neighbor);
}

// 법선과 반사 벡터를 채운다. MaterialNeighborX와 MaterialNeighborY를 먼저 채워야 한다.
void FinishRayMaterialInputs(inout MaterialInputs inputs) {
    VertexInputFinishMaterialInputs(inputs);
    FinishRayMaterialNeighbor(MaterialNeighborX, inputs);
    FinishRayMaterialNeighbor(MaterialNeighborY, inputs);
}
