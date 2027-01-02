// 머티리얼 셰이더로 Polyte 삼각형을 그리는 pass가 함께 쓰는 정점 읽기다(Docs/Design/Polyte 5.7.2절과 5.8절).
// polytePages, polyteAttachments, polyteVisibleRead, polyteBinStateRead, polyteSections를 선언하는 파라미터 묶음과 MeshPassCommon.rsh를
// 먼저 include한다.
//
// 그리기 하나가 목록 하나다: MeshDraw.instanceListOffset이 목록의 줄 번호, MeshDraw.vertexInputRecord가 셰이딩 bin
// 번호이고 instance 하나가 목록의 cluster 하나다.
//
// 보통은 머티리얼이 깊이를 정하는 섹션만 그린다. MESH_PASS_POLYTE_EVERY_SECTION이 1이면 bin의 섹션을 모두 그린다
// (목록이 PolyteListEveryBin일 때).
//
// 변위 머티리얼은 cluster 대신 나눈 작은 삼각형을 그린다(9.4절): instance는 하나이고 정점 셋이 줄의 작은 삼각형 하나다.
// polyteTessellationRead, polyteDisplacement, polytePatchTable을 더 읽는다. pass는 그 clip 위치를 구하는 MESH_PASS_POLYTE_CLIP_POSITION을
// 먼저 정의할 수 있다(없으면 view의 것). 깊이만 다르면 되므로 w만 쓴다.
//
// 그리기 하나에 view 여럿이 섞이는 pass는 둘을 더 정의한다. MESH_PASS_POLYTE_BEGIN(visible)은 머티리얼을 계산하기 전에 cluster의
// 자리를 주고, MESH_PASS_POLYTE_DISPLACEMENT_IN_VIEW(use)는 줄의 변위 값을 그 view의 값으로 바꾼다.
#pragma once

#ifndef MESH_PASS_POLYTE_EVERY_SECTION
#define MESH_PASS_POLYTE_EVERY_SECTION 0
#endif
#ifndef MESH_PASS_POLYTE_CLIP_POSITION
#define MESH_PASS_POLYTE_CLIP_POSITION(translated) MeshPassClipPosition(translated)
#endif
#ifndef MESH_PASS_POLYTE_BEGIN
#define MESH_PASS_POLYTE_BEGIN(visible)
#endif
#ifndef MESH_PASS_POLYTE_DISPLACEMENT_IN_VIEW
#define MESH_PASS_POLYTE_DISPLACEMENT_IN_VIEW(use) (use)
#endif
#if MATERIAL_USES_DISPLACEMENT && !MESH_PASS_POLYTE_EVERY_SECTION
#define MESH_PASS_POLYTE_DISPLACED 1
#else
#define MESH_PASS_POLYTE_DISPLACED 0
#endif

#include "/Engine/Private/BasePass/MeshPassPolyteTriangle.rsh"
#include "/Engine/Private/Polyte/PolyteCullSide.rsh"
#if MESH_PASS_POLYTE_DISPLACED
#include "/Engine/Private/Polyte/PolyteDisplacementTable.rsh"
#include "/Engine/Private/Polyte/PolytePatchTable.rsh"
#endif
#include "/Engine/Private/Polyte/PolyteVisibility.rsh"
#include "/Engine/Shared/PolyteShadingLayout.h"
#include "/Engine/Shared/PolyteVisibilityLayout.h"

struct MeshPassPolyteCorner {
    // 이 bin의 것이 아니거나 숨긴 삼각형이면 거짓이고, 나머지 값은 0이다.
    bool visible;
    uint row;
    // 삼각형의 섹션 번호와 그 상태(PolyteSections)다.
    uint section;
    uint state;
    // 삼각형의 번호(PolyteSurfaceCode)와 버리는 쪽(PolyteCullSideOf)이다.
    uint2 surface;
#if MESH_PASS_POLYTE_DISPLACED
    // 밀린 자리의 정점 값이다.
    VertexInputVaryings vertex;
#else
    VertexInputAttributes input;
#endif
};

// 섹션 하나의 상태다(PolyteInstance.rsh의 PolyteSectionState와 같다 — 메시 pass의 GPU Scene을 읽는다).
uint MeshPassPolyteSectionState(uint row, uint clusterFlags, uint section) {
    const uint start =
        (uint)sceneResources_instanceData[row * GpuSceneInstanceFloat4Count + GpuSceneWorldOffsetFloat4].w;
    return start != 0u ? PolyteDrawnSectionState(polyteSections[start - 1u + section], clusterFlags) : 0u;
}

// 섹션을 이 pass의 bin이 그리는가다.
bool IsMeshPassPolyteSection(uint state, uint bin) {
    const uint shown = state & (PolyteSectionMaterialRaster | PolyteSectionHidden);
#if MESH_PASS_POLYTE_EVERY_SECTION
    return (shown & PolyteSectionHidden) == 0u && state >> PolyteSectionBinShift == bin;
#else
    return shown == PolyteSectionMaterialRaster && state >> PolyteSectionBinShift == bin;
#endif
}

// 앞면이 도는 방향이 반대인가다. 음수 배율, 거울상으로 시작하는 곡선, 거울상으로 놓은 부품 가운데 참인 것이 홀수일 때다
// (Renderer 56.5절 — PolyteDeform.rsh의 PolyteIsFlipped와 같다). 변위로 민 삼각형도 같은 규칙이다.
bool IsMeshPassPolyteFlipped(PolyteDrawCluster draw) {
    const GpuSceneInstance instance = LoadGpuSceneInstance(draw.row);
    const bool mirrored =
        PolyteAttachmentIsMirrored(sceneResources_instanceData, polyteAttachments, draw.row, draw.attachment);
    const bool negative = ((instance.flags & GpuSceneInstanceFlagNegativeDeterminant) != 0u) != mirrored;
    if (StaticMeshBends(instance)) {
        return negative != (SplineMeshFacingSign(LoadSplineMesh(instance, false)) < 0.0);
    }

    return negative;
}

#if MESH_PASS_POLYTE_DISPLACED
// UV를 채널마다 shifts만큼 u나 v로 옮긴 이웃 자리의 머티리얼 입력이다.
MaterialInputs MeshPassPolyteDisplacementInputs(VertexInputVaryings vertex, float4 shifts, bool alongU, uint corner) {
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
// 값과 줄마다의 값으로만 정한다. 텍스처의 mip은 UV 밀도와 깊이로 정하므로(9.2절) 삼각형마다 다르지 않다.
VertexInputVaryings MeshPassPolyteDisplacedVertex(MeshPassPolyteAttributes attributes, uint row, uint section,
                                                  float3 weights) {
    const GpuSceneInstance instance = LoadGpuSceneInstance(row);
    const float3x3 toWorld = GpuSceneLocalToWorldLinear(instance);
    VertexInputVaryings vertices[3];
    float3 normals[3];
    [unroll]
    for (uint corner = 0u; corner < 3u; ++corner) {
        vertices[corner] = MeshPassMaterialVertex(attributes.corners[corner], row);
        normals[corner] = mul(MeshPassPolyteLocalNormal(attributes.corners[corner], instance), toWorld);
    }

    VertexInputVaryings vertex = VertexInputInterpolate(vertices, weights);
    const float3 base = PolytePatchMix(vertices[0].translatedWorldPosition, vertices[1].translatedWorldPosition,
                                       vertices[2].translatedWorldPosition, weights);
    vertex.position = MeshPassClipPosition(base);
    const PolyteDisplacementUse use =
        MESH_PASS_POLYTE_DISPLACEMENT_IN_VIEW(LoadPolyteDisplacement(MeshDraw.instanceListOffset));
    const float scale =
        sqrt(max(dot(toWorld[0], toWorld[0]), max(dot(toWorld[1], toWorld[1]), dot(toWorld[2], toWorld[2]))));
    precise const float4 clip = MESH_PASS_POLYTE_CLIP_POSITION(base);
    // 작은 삼각형의 변이 덮는 길이다.
    const float footprint = max(clip.w, use.nearDepth) / max(use.scale * scale, 1.0e-20);
    const float4 densities = MeshPassPolyteUvDensities(row, section);
    const float4 shifts = float4(densities.x > 0.0 ? footprint / densities.x : 0.0,
                                 densities.y > 0.0 ? footprint / densities.y : 0.0,
                                 densities.z > 0.0 ? footprint / densities.z : 0.0,
                                 densities.w > 0.0 ? footprint / densities.w : 0.0);
    MaterialNeighborX = MeshPassPolyteDisplacementInputs(vertex, shifts, true, 1u);
    MaterialNeighborY = MeshPassPolyteDisplacementInputs(vertex, shifts, false, 2u);
    const MaterialInputs inputs = MeshPassPolyteDisplacementInputs(vertex, float4(0.0, 0.0, 0.0, 0.0), true, 0u);
    const float offset = PolyteDisplacementLength(
        use.displacement, EvaluateMaterialDisplacement(inputs),
        PolyteDisplacementFade(use.displacement, clip.w / max(scale, 1.0e-20)), use.isShadow);
    precise const float3 displaced = base + PolytePatchMix(normals[0], normals[1], normals[2], weights) * offset;
    vertex.translatedWorldPosition = displaced;
    vertex.position = MeshPassClipPosition(displaced);
    return vertex;
}

MeshPassPolyteCorner LoadMeshPassPolyteCorner(uint vertexId, uint instanceId) {
    const uint start = polyteTessellationRead.Load((PolyteTessellationHeaderWords +
                                                    MeshDraw.instanceListOffset * PolyteBinStateWords +
                                                    PolyteBinStateStart) * 4u);
    const uint micro = polyteTessellationRead.Load((start + vertexId / 3u) * 4u);
    const uint place = (polyteTessellationRead.Load(PolyteTessellationPatchStart * 4u) +
                        (micro >> PolyteMicroPatchShift) * PolytePatchWords) * 4u;
    const uint4 patch = polyteTessellationRead.Load4(place);
    const uint3 factors = UnpackPolytePatchFactors(polyteTessellationRead.Load(place + 16u));
    const uint visible = (patch.x >> PolyteVisibilityTriangleBits) - 1u;
    MESH_PASS_POLYTE_BEGIN(visible);
    const PolyteDrawCluster draw = LoadPolyteDrawCluster(visible);
    const PolyteCluster cluster = LoadPolyteCluster(polytePages, draw.place);
    const uint index = patch.x & PolyteVisibilityTriangleMask;
    const uint section = LoadPolyteSection(polytePages, cluster, index);
    const uint state = MeshPassPolyteSectionState(draw.row, draw.flags, section);
    const bool flipped = IsMeshPassPolyteFlipped(draw);
    const float3 weights = PolytePatchWeights(
        PolyteMicroCorner(polytePatchTable, FindPolytePatchPattern(polytePatchTable, factors), patch.yzw,
                          micro & PolyteMicroTriangleMask, vertexId % 3u));
    MeshPassPolyteCorner result = (MeshPassPolyteCorner)0;
    result.visible = true;
    result.row = draw.row;
    result.section = section;
    result.state = state;
    result.surface = uint2(patch.x, PolyteCullSideOf(state, draw.flags, flipped));
    result.vertex = MeshPassPolyteDisplacedVertex(LoadMeshPassPolyteAttributes(draw, cluster, index), draw.row,
                                                  section, weights);
    return result;
}

VertexInputVaryings MeshPassPolyteCornerVertex(MeshPassPolyteCorner corner) {
    return corner.vertex;
}

float4 MeshPassPolyteCornerClipPosition(MeshPassPolyteCorner corner) {
    return corner.vertex.position;
}
#else
// 이 instance가 그리는 cluster의 보이는 목록 안 자리다.
uint LoadMeshPassPolyteListItem(uint instanceId) {
    const uint list = MeshDraw.instanceListOffset;
    const uint first = polyteBinStateRead.Load((list * PolyteBinStateWords + PolyteBinStateStart) * 4u);
    return polyteBinStateRead.Load((first + instanceId) * 4u);
}

MeshPassPolyteCorner LoadMeshPassPolyteCorner(uint vertexId, uint instanceId) {
    const uint bin = MeshDraw.vertexInputRecord;
    const uint visible = LoadMeshPassPolyteListItem(instanceId);
    MESH_PASS_POLYTE_BEGIN(visible);
    const PolyteDrawCluster draw = LoadPolyteDrawCluster(visible);
    const PolyteCluster cluster = LoadPolyteCluster(polytePages, draw.place);
    const uint index = vertexId / 3u;
    MeshPassPolyteCorner result = (MeshPassPolyteCorner)0;
    if (index < cluster.triangleCount) {
        const uint section = LoadPolyteSection(polytePages, cluster, index);
        const uint state = MeshPassPolyteSectionState(draw.row, draw.flags, section);
        if (IsMeshPassPolyteSection(state, bin)) {
            const bool flipped = IsMeshPassPolyteFlipped(draw);
            result.visible = true;
            result.row = draw.row;
            result.section = section;
            result.state = state;
            result.surface =
                uint2(PolyteSurfaceCode(visible, index), PolyteCullSideOf(state, draw.flags, flipped));
            result.input = LoadMeshPassPolyteAttributes(draw, cluster, index).corners[vertexId % 3u];
        }
    }

    return result;
}

// 보이는 모서리의 픽셀 입력 전체다.
VertexInputVaryings MeshPassPolyteCornerVertex(MeshPassPolyteCorner corner) {
    return MeshPassMaterialVertex(corner.input, corner.row);
}

// 보이는 모서리의 clip 위치다.
float4 MeshPassPolyteCornerClipPosition(MeshPassPolyteCorner corner) {
    return MeshPassMaterialClipPosition(corner.input, corner.row);
}
#endif

// 삼각형이 버려지는 위치다.
float4 MeshPassPolyteNoPosition() {
    return asfloat(0x7FC00000u).xxxx;
}
