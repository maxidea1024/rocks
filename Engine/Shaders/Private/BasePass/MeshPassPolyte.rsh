// Polyte 정점 입력의 단계 입출력과 진입 함수다(Docs/Design/Polyte 6.2.2–6.2.3절). MeshPassCommon.rsh가 메시 pass의
// 정점 함수를 정의한 뒤 include한다.
//
// 그리기 하나가 셰이딩 bin 하나다: MeshDraw.vertexInputRecord가 bin 번호이고 instance 하나가 8 × 8 타일이다. 깊이
// 대상은 머티리얼 깊이이고 비교가 Equal이므로 그 bin의 픽셀만 남는다.
#pragma once

#include "/Engine/Generated/RendererShaders/PolyteSurfaceParameters.rsh"
#include "/Engine/Private/BasePass/MeshPassPolyteTriangle.rsh"
#include "/Engine/Private/Polyte/PolyteBarycentrics.rsh"
#include "/Engine/Private/Polyte/PolyteMaterialBin.rsh"
#include "/Engine/Private/Polyte/PolyteVisibility.rsh"
#if MATERIAL_USES_DISPLACEMENT
#include "/Engine/Private/Common/SceneDepthPosition.rsh"
#include "/Engine/Private/Polyte/PolyteDisplacement.rsh"
#endif

// 이 픽셀(center), 오른쪽, 아래의 정점 값이다. 이웃은 같은 표면 위의 자리다.
struct MeshPassPolyteCorners {
    VertexInputVaryings center;
    VertexInputVaryings right;
    VertexInputVaryings below;
    bool isFrontFace;
    // 법선이 이미 보는 쪽이라 양면의 부호가 늘 1이다.
    bool isVoxel;
};

#include "/Engine/Private/BasePass/MeshPassPolyteVoxel.rsh"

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

#if MATERIAL_SUPPLY_LIGHTMAP
// 이 픽셀의 GPU Scene 행이다. MeshPassPolyteStagePixel이 채우고 라이트맵 표본이 읽는다(Renderer 30.8.2절).
static uint MeshPassPolyteRow;
#endif

// 삼각형 하나를 정적 메시의 정점 셰이더처럼 계산한 결과다.
struct MeshPassTriangle {
    VertexInputVaryings vertices[3];
    float4 clip[3];
#if MATERIAL_USES_DISPLACEMENT
    // 밀기 전의 삼각형이 앞면인가다. 양면 머티리얼의 법선은 이것으로 뒤집는다.
    bool isFrontFace;
#endif
};

#if MATERIAL_USES_DISPLACEMENT
// 보이는 자리가 이 삼각형 위에 오도록 세 꼭짓점을 법선 쪽으로 같은 길이만큼 민다(9.6절). 그 뒤의 무게중심 좌표, 깊이, 이웃
// 픽셀은 보통 삼각형과 같은 식이다. 이전 프레임의 변위는 지금과 같다고 본다.
void MeshPassPolyteDisplace(inout MeshPassTriangle surface, float3 normals[3], float3 position) {
    const PolyteDisplacedPlace place = FindPolyteDisplacedPlace(
        surface.vertices[0].translatedWorldPosition, surface.vertices[1].translatedWorldPosition,
        surface.vertices[2].translatedWorldPosition, normals[0], normals[1], normals[2], position);
    surface.isFrontFace = IsPolyteTriangleFront(surface.clip[0], surface.clip[1], surface.clip[2], place.weights);
    [unroll]
    for (uint corner = 0u; corner < 3u; ++corner) {
        const float3 offset = normals[corner] * place.offset;
        const float3 displaced = surface.vertices[corner].translatedWorldPosition + offset;
        surface.vertices[corner].translatedWorldPosition = displaced;
        surface.clip[corner] = MeshPassClipPosition(displaced);
        surface.vertices[corner].position = surface.clip[corner];
#if VERTEX_INPUT_PREVIOUS_POSITION
        VertexInputSetPreviousPosition(surface.vertices[corner],
                                       VertexInputGetPreviousPosition(surface.vertices[corner]) + offset);
#endif
    }
}
#endif

// pixel은 SV_Position의 xy, depth는 거기에 래스터가 남긴 깊이다. 변위 머티리얼만 쓴다.
MeshPassTriangle MeshPassPolyteTriangle(PolyteDrawCluster draw, PolyteCluster cluster, uint triangleIndex, float2 pixel,
                                        float depth) {
    const MeshPassPolyteAttributes attributes = LoadMeshPassPolyteAttributes(draw, cluster, triangleIndex);
    MeshPassTriangle result;
    [unroll]
    for (uint corner = 0u; corner < 3u; ++corner) {
        const VertexInputAttributes input = attributes.corners[corner];
        VertexInputVaryings vertex = MeshPassMaterialVertex(input, draw.row);
#if VERTEX_INPUT_PREVIOUS_POSITION
        VertexInputSetPreviousPosition(
            vertex, MeshPassPreviousTranslatedPosition(input, VertexInputGetIntermediates(input, draw.row)));
#endif
        result.vertices[corner] = vertex;
        result.clip[corner] = vertex.position;
    }

#if MATERIAL_USES_DISPLACEMENT
    const GpuSceneInstance instance = LoadGpuSceneInstance(draw.row);
    const float3x3 toWorld = GpuSceneLocalToWorldLinear(instance);
    float3 normals[3];
    [unroll]
    for (uint index = 0u; index < 3u; ++index) {
        normals[index] = mul(MeshPassPolyteLocalNormal(attributes.corners[index], instance), toWorld);
    }

    MeshPassPolyteDisplace(result, normals, ScreenToTranslatedWorld(pixel, depth));
#endif
    return result;
}

// 삼각형 위 한 자리의 정점 값이다.
VertexInputVaryings MeshPassPolyteVaryings(MeshPassTriangle surface, float3 weights, float2 pixel) {
    VertexInputVaryings varyings = VertexInputInterpolate(surface.vertices, weights);
    const float4 clip = surface.clip[0] * weights.x + surface.clip[1] * weights.y + surface.clip[2] * weights.z;
    varyings.position = float4(pixel, clip.z / clip.w, clip.w);
    return varyings;
}

// pixel과 ndc, depth의 뜻은 MeshPassPolyteVoxelCorners와 같다.
MeshPassPolyteCorners MeshPassPolyteTriangleCorners(PolyteDrawCluster draw, PolyteCluster cluster, uint triangleIndex,
                                                    float2 pixel, float2 ndc, float depth) {
    const MeshPassTriangle surface = MeshPassPolyteTriangle(draw, cluster, triangleIndex, pixel, depth);
    const PolyteWeights weights =
        PolyteBarycentricsWithNeighbors(surface.clip[0], surface.clip[1], surface.clip[2], ndc,
                                        float2(invRenderSize.x * 2.0, invRenderSize.y * -2.0));
    MeshPassPolyteCorners corners;
    corners.center = MeshPassPolyteVaryings(surface, weights.center, pixel);
    corners.right = MeshPassPolyteVaryings(surface, weights.right, pixel + float2(1.0, 0.0));
    corners.below = MeshPassPolyteVaryings(surface, weights.below, pixel + float2(0.0, 1.0));
#if MATERIAL_USES_DISPLACEMENT
    corners.isFrontFace = surface.isFrontFace;
#else
    corners.isFrontFace = weights.isFrontFace;
#endif
    corners.isVoxel = false;
    return corners;
}

// 그 자리의 머티리얼 입력이다. corner는 0 = 이 픽셀, 1 = 오른쪽, 2 = 아래다.
MaterialInputs MeshPassPolyteInputs(VertexInputVaryings varyings, uint corner, MeshPassPolyteCorners corners) {
    MaterialInputs inputs = VertexInputGetMaterialInputs(varyings, corners.isFrontFace);
    inputs.twoSidedSign = corners.isVoxel ? 1.0 : inputs.twoSidedSign;
    inputs.derivativeCorner = corner;
    MaterialPassStoreTexCoords(corner);
#if MATERIAL_SUPPLY_LIGHTMAP
    MaterialPassCornerLightmapUvs[corner] = VertexInputGetLightmapUv(varyings);
#endif
    return inputs;
}

// 이웃 픽셀의 법선은 노멀맵을 다시 읽지 않고, 정점 법선이 달라진 만큼을 이 픽셀의 법선에 더한다.
void MeshPassFinishNeighbor(inout MaterialInputs neighbor, MaterialInputs inputs) {
    neighbor.pixelNormal =
        normalize(inputs.pixelNormal + (neighbor.vertexNormal - inputs.vertexNormal) * inputs.twoSidedSign);
    neighbor.reflectionVector = VertexInputReflectionVector(neighbor);
}

// 보이는 픽셀 하나다.
struct MeshPassPolytePixel {
    PolyteDrawCluster draw;
    // 래스터가 남긴 깊이다(PDO가 민 뒤다).
    float depth;
    // 이 픽셀로 보간한 정점 값이다.
    VertexInputVaryings varyings;
    MaterialInputs inputs;
};

// pixel은 SV_Position의 xy다.
MeshPassPolytePixel MeshPassPolyteStagePixel(float2 pixel) {
    BeginMaterialVirtualTexture(pixel);
    const float2 place = pixel - viewRectMin;
    const PolyteSurface visible = DecodePolyteSurface(polyteVisibilityRead.Load(int3(int2(place), 0)));
    MeshPassPolytePixel result;
    result.draw = LoadPolyteDrawCluster(visible.visible);
#if MATERIAL_SUPPLY_LIGHTMAP
    MeshPassPolyteRow = result.draw.row;
#endif
    result.depth = visible.depth;
    const float2 ndc = float2(place.x * invRenderSize.x * 2.0 - 1.0, 1.0 - place.y * invRenderSize.y * 2.0);
    const PolyteCluster cluster = LoadPolyteCluster(polytePages, result.draw.place);
    MeshPassPolyteCorners corners;
    [branch]
    if (cluster.brickCount != 0u) {
        corners =
            MeshPassPolyteVoxelCorners(result.draw, cluster, visible.triangleIndex, pixel, ndc, visible.depth);
    } else {
        corners =
            MeshPassPolyteTriangleCorners(result.draw, cluster, visible.triangleIndex, pixel, ndc, visible.depth);
    }

    MaterialNeighborX = MeshPassPolyteInputs(corners.right, 1u, corners);
    MaterialNeighborY = MeshPassPolyteInputs(corners.below, 2u, corners);
    result.varyings = corners.center;
    MaterialInputs inputs = MeshPassPolyteInputs(corners.center, 0u, corners);
    // 깊이를 읽는 머티리얼과 뒤의 pass가 같은 값을 쓰게 래스터가 남긴 깊이로 둔다.
    inputs.svPosition.z = visible.depth;
    VertexInputFinishMaterialInputs(inputs);
    MeshPassFinishNeighbor(MaterialNeighborX, inputs);
    MeshPassFinishNeighbor(MaterialNeighborY, inputs);
    result.inputs = inputs;
    return result;
}

// SV_IsFrontFace는 타일 사각형의 것이라 쓰지 않는다.
MaterialInputs MeshPassStagePixelInputs(MeshPassPixelInput stage, bool isTileFrontFace) {
    return MeshPassPolyteStagePixel(stage.position.xy).inputs;
}

// 타일에는 물체 하나의 행이 없다. 이 값을 쓰는 덧그리는 피드백(VirtualTextureFeedbackPass.rsh)을 적지 않는다.
uint MeshPassStageInstanceIndex(MeshPassPixelInput stage) {
    return 0u;
}
