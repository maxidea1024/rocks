// Polyte 정점 입력의 단계 입출력과 진입 함수다(Docs/Design/Polyte 6.2.2–6.2.3절). MeshPassCommon.rsh가 메시 pass의
// 정점 함수를 정의한 뒤 include한다.
//
// 그리기 하나가 셰이딩 bin 하나다: MeshDraw.vertexInputRecord가 bin 번호이고 instance 하나가 8 × 8 타일이다. 깊이
// 대상은 머티리얼 깊이이고 비교가 Equal이므로 그 bin의 픽셀만 남는다.
#pragma once

#include "/Engine/Generated/RendererShaders/PolyteSurfaceParameters.rsh"
#include "/Engine/Private/Polyte/PolyteAttributes.rsh"
#include "/Engine/Private/Polyte/PolyteBarycentrics.rsh"
#include "/Engine/Private/Polyte/PolyteDrawCluster.rsh"
#include "/Engine/Private/Polyte/PolyteMaterialBin.rsh"
#include "/Engine/Private/Polyte/PolyteVisibility.rsh"

struct MeshPassVertexInput {
    uint vertexId : SV_VertexID;
};

struct MeshPassPixelInput {
    precise float4 position : SV_Position;
};

// 타일을 덮는 삼각형 둘의 모서리다. 가장자리 타일은 view 밖으로 나가고 scissor가 자른다.
MeshPassPixelInput MeshPassStageVertex(MeshPassVertexInput input, uint instanceId) {
    const uint2 corners[PolyteShadingTileVertices] = {uint2(0u, 0u), uint2(1u, 0u), uint2(0u, 1u),
                                                      uint2(0u, 1u), uint2(1u, 0u), uint2(1u, 1u)};
    const uint bin = MeshDraw.vertexInputRecord;
    const uint first = polyteBinStateRead.Load((bin * PolyteBinStateWords + PolyteBinStateStart) * 4u);
    const uint tile = polyteTileListRead.Load((first + instanceId) * 4u);
    const uint2 place = uint2(tile & PolyteBitMask(PolyteShadingTileShift), tile >> PolyteShadingTileShift);
    const float2 target = float2((place + corners[input.vertexId]) * PolyteShadingTileSize) * invRenderSize;
    MeshPassPixelInput output;
    output.position = float4(target.x * 2.0 - 1.0, 1.0 - target.y * 2.0, PolyteMaterialDepthOf(bin), 1.0);
    return output;
}

// 삼각형 하나를 정적 메시의 정점 셰이더처럼 계산한 결과다.
struct MeshPassTriangle {
    VertexInputVaryings vertices[3];
    float4 clip[3];
};

MeshPassTriangle MeshPassPolyteTriangle(PolyteDrawCluster draw, uint triangleIndex) {
    const PolyteCluster cluster = LoadPolyteCluster(polytePages, draw.place);
    const PolyteAttributeLayout attributes = LoadPolyteAttributeLayout(polytePages, draw.place);
    const uint3 corners = LoadPolyteTriangle(polytePages, cluster, triangleIndex);
    float3 positions[3];
    float2 uvs[3];
    PolyteVertexFrame frames[3];
    uint corner;
    [unroll]
    for (corner = 0u; corner < 3u; ++corner) {
        positions[corner] = LoadPolytePosition(polytePages, cluster, corners[corner]);
        uvs[corner] = LoadPolyteUv(polytePages, attributes, corners[corner], 0u);
        frames[corner] = LoadPolyteVertexFrame(polytePages, attributes, corners[corner]);
    }

    if (attributes.tangentBits == 0u) {
        MakePolyteTangents(positions, uvs, frames);
    }

    MeshPassTriangle result;
    [unroll]
    for (corner = 0u; corner < 3u; ++corner) {
        VertexInputAttributes input;
        input.position = positions[corner];
        input.tangent = float4(frames[corner].tangent, 1.0);
        input.normal = float4(frames[corner].normal, frames[corner].binormalSign);
        input.color = frames[corner].color;
#if STATIC_MESH_TEXCOORD_PAIRS > 0
        input.texCoords0 = float4(uvs[corner], LoadPolyteUv(polytePages, attributes, corners[corner], 1u));
#endif
#if STATIC_MESH_TEXCOORD_PAIRS > 1
        input.texCoords1 = float4(LoadPolyteUv(polytePages, attributes, corners[corner], 2u),
                                  LoadPolyteUv(polytePages, attributes, corners[corner], 3u));
#endif
#if STATIC_MESH_TEXCOORD_PAIRS > 2
        input.texCoords2 = float4(LoadPolyteUv(polytePages, attributes, corners[corner], 4u),
                                  LoadPolyteUv(polytePages, attributes, corners[corner], 5u));
#endif
#if STATIC_MESH_TEXCOORD_PAIRS > 3
        input.texCoords3 = float4(LoadPolyteUv(polytePages, attributes, corners[corner], 6u),
                                  LoadPolyteUv(polytePages, attributes, corners[corner], 7u));
#endif
        const VertexInputVaryings vertex = MeshPassMaterialVertex(input, draw.row);
        result.vertices[corner] = vertex;
        result.clip[corner] = vertex.position;
    }

    return result;
}

// 삼각형 위 한 자리의 머티리얼 입력이다. corner는 0 = 이 픽셀, 1 = 오른쪽, 2 = 아래다.
MaterialInputs MeshPassPolyteInputs(MeshPassTriangle surface, float3 weights, float2 pixel, uint corner,
                                    bool isFrontFace) {
    VertexInputVaryings varyings = VertexInputInterpolate(surface.vertices, weights);
    const float4 clip = surface.clip[0] * weights.x + surface.clip[1] * weights.y + surface.clip[2] * weights.z;
    varyings.position = float4(pixel, clip.z / clip.w, clip.w);
    MaterialInputs inputs = VertexInputGetMaterialInputs(varyings, isFrontFace);
    inputs.derivativeCorner = corner;
    MaterialPassStoreTexCoords(corner);
    return inputs;
}

// 이웃 픽셀의 법선은 노멀맵을 다시 읽지 않고, 정점 법선이 달라진 만큼을 이 픽셀의 법선에 더한다.
void MeshPassFinishNeighbor(inout MaterialInputs neighbor, MaterialInputs inputs) {
    neighbor.pixelNormal =
        normalize(inputs.pixelNormal + (neighbor.vertexNormal - inputs.vertexNormal) * inputs.twoSidedSign);
    neighbor.reflectionVector = VertexInputReflectionVector(neighbor);
}

// SV_IsFrontFace는 타일 사각형의 것이라 쓰지 않는다.
MaterialInputs MeshPassStagePixelInputs(MeshPassPixelInput stage, bool isTileFrontFace) {
    const float2 place = stage.position.xy - viewRectMin;
    const PolyteSurface visible = DecodePolyteSurface(polyteVisibilityRead.Load(int3(int2(place), 0)));
    const MeshPassTriangle surface =
        MeshPassPolyteTriangle(LoadPolyteDrawCluster(visible.visible), visible.triangleIndex);
    const float2 ndc = float2(place.x * invRenderSize.x * 2.0 - 1.0, 1.0 - place.y * invRenderSize.y * 2.0);
    const PolyteWeights weights =
        PolyteBarycentricsWithNeighbors(surface.clip[0], surface.clip[1], surface.clip[2], ndc,
                                        float2(invRenderSize.x * 2.0, invRenderSize.y * -2.0));
    const float2 pixel = stage.position.xy;
    MaterialNeighborX =
        MeshPassPolyteInputs(surface, weights.right, pixel + float2(1.0, 0.0), 1u, weights.isFrontFace);
    MaterialNeighborY =
        MeshPassPolyteInputs(surface, weights.below, pixel + float2(0.0, 1.0), 2u, weights.isFrontFace);
    MaterialInputs inputs = MeshPassPolyteInputs(surface, weights.center, pixel, 0u, weights.isFrontFace);
    // 깊이를 읽는 머티리얼과 뒤의 pass가 같은 값을 쓰게 래스터가 남긴 깊이로 둔다.
    inputs.svPosition.z = visible.depth;
    VertexInputFinishMaterialInputs(inputs);
    MeshPassFinishNeighbor(MaterialNeighborX, inputs);
    MeshPassFinishNeighbor(MaterialNeighborY, inputs);
    return inputs;
}
