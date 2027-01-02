// Polyte 정점 입력이 page에서 삼각형이나 정점 하나의 속성을 읽는 함수다(Docs/Design/Polyte 6.2.3절). 정적 메시의 정점
// 버퍼에서 읽은 것과 같은 VertexInputAttributes를 준다. polytePages, polyteAttachments, polyteVisibleRead,
// polyteSections를 선언하는 파라미터 묶음과 정점 입력을 먼저 include한다.
#pragma once

#include "/Engine/Private/Polyte/PolyteAttributes.rsh"
#include "/Engine/Private/Polyte/PolyteDrawCluster.rsh"
#include "/Engine/Private/Polyte/PolytePage.rsh"
#include "/Engine/Private/Polyte/PolytePose.rsh"
#include "/Engine/Shared/PolyteVisibilityLayout.h"

struct MeshPassPolyteAttributes {
    VertexInputAttributes corners[3];
};

// 정점 하나의 UV를 정점 버퍼에서 읽은 것처럼 채운다.
void LoadMeshPassPolyteTexCoords(inout VertexInputAttributes input, PolyteAttributeLayout attributes, uint vertexIndex,
                                 uint row) {
#if STATIC_MESH_TEXCOORD_PAIRS > 0
    input.texCoords0 = float4(LoadPolyteUv(polytePages, attributes, vertexIndex, 0u),
                              LoadPolyteUv(polytePages, attributes, vertexIndex, 1u));
#endif
#if STATIC_MESH_TEXCOORD_PAIRS > 1
    input.texCoords1 = float4(LoadPolyteUv(polytePages, attributes, vertexIndex, 2u),
                              LoadPolyteUv(polytePages, attributes, vertexIndex, 3u));
#endif
#if STATIC_MESH_TEXCOORD_PAIRS > 2
    input.texCoords2 = float4(LoadPolyteUv(polytePages, attributes, vertexIndex, 4u),
                              LoadPolyteUv(polytePages, attributes, vertexIndex, 5u));
#endif
#if STATIC_MESH_TEXCOORD_PAIRS > 3
    input.texCoords3 = float4(LoadPolyteUv(polytePages, attributes, vertexIndex, 6u),
                              LoadPolyteUv(polytePages, attributes, vertexIndex, 7u));
#endif
#if STATIC_MESH_LIGHTMAP_TEXCOORD
    // 정적 메시는 채널이 든 쌍에서 홀짝으로 고른다(GetVertexInputLightmapMeshUv). 어느 쪽을 골라도 같은 값이다.
    input.lightmapTexCoordPair =
        LoadPolyteUv(polytePages, attributes, vertexIndex, GpuSceneLightmapTexCoordIndex(row)).xyxy;
#endif
}

// 섹션의 UV 채널마다 UV 1이 덮는 길이(인스턴스 배율 1의 cm)다. 모르면 0이다(Shared/PolyteVisibilityLayout.h).
float4 MeshPassPolyteUvDensities(uint row, uint section) {
    const uint start =
        (uint)sceneResources_instanceData[row * GpuSceneInstanceFloat4Count + GpuSceneWorldOffsetFloat4].w;
    const uint first = start - 1u - PolyteSectionValueWords * (section + 1u);
    const uint2 words = uint2(polyteSections[first], polyteSections[first + 1u]);
    return float4(f16tof32(words.x & 0xFFFFu), f16tof32(words.x >> 16u), f16tof32(words.y & 0xFFFFu),
                  f16tof32(words.y >> 16u));
}

// cluster의 정점을 읽고 옮기는 데 함께 쓰는 값이다.
struct MeshPassPolyteVertices {
    PolyteCluster cluster;
    PolyteAttributeLayout attributes;
    PolytePose pose;
    PolytePose previousPose;
    uint row;
};

MeshPassPolyteVertices OpenMeshPassPolyteVertices(PolyteDrawCluster draw, PolyteCluster cluster) {
    MeshPassPolyteVertices vertices;
    vertices.cluster = cluster;
    vertices.attributes = LoadPolyteAttributeLayout(polytePages, draw.place);
    vertices.pose = LoadPolytePose(sceneResources_instanceData, sceneResources_skinData, polyteAttachments, draw.row,
                                   draw.attachment, cluster, false);
    vertices.previousPose = LoadPolytePose(sceneResources_instanceData, sceneResources_skinData, polyteAttachments,
                                           draw.row, draw.attachment, cluster, true);
    vertices.row = draw.row;
    return vertices;
}

// 저장한 위치(unplaced)와 frame을 제자리로 옮겨 정점 버퍼에서 읽은 것처럼 채운다. 스킨 메시는 뼈로, 조립 메시의 부품은
// 붙임의 변환으로 옮긴 값이다(8.7절, 11.5.3절). 스플라인 메시는 정점 입력이 휜다(StaticMeshVertexFetch.rsh).
VertexInputAttributes PlaceMeshPassPolyteVertex(MeshPassPolyteVertices vertices, uint vertexIndex, float3 unplaced,
                                                PolyteVertexFrame frame) {
    VertexInputAttributes input;
    input.position = unplaced;
    input.previousPosition = unplaced;
    if (PolytePoseMoves(vertices.pose)) {
        const PolyteSkinMatrix blend = LoadPolytePoseMatrix(polytePages, sceneResources_skinData, vertices.cluster,
                                                            vertexIndex, vertices.pose);
        input.position = PolyteSkinPosition(blend, unplaced);
        input.previousPosition =
            PolyteSkinPosition(LoadPolytePoseMatrix(polytePages, sceneResources_skinData, vertices.cluster,
                                                    vertexIndex, vertices.previousPose),
                               unplaced);
        frame.normal = PolytePoseNormal(vertices.pose, blend, frame.normal);
        frame.tangent = PolyteSkinDirection(blend, frame.tangent);
        frame.binormalSign *= vertices.pose.mirrored ? -1.0 : 1.0;
    }

    input.tangent = float4(frame.tangent, 1.0);
    input.normal = float4(frame.normal, frame.binormalSign);
    input.color = frame.color;
    LoadMeshPassPolyteTexCoords(input, vertices.attributes, vertexIndex, vertices.row);
    return input;
}

// 정점 하나만 읽는다. tangent를 담지 않은 cluster는 법선에서 tangent를 만든다(UE GetNaniteFallbackTangent). 삼각형에서
// 구한 것(LoadMeshPassPolyteAttributes)과 방향이 다르므로, 표면의 자리만 정하는 래스터가 쓴다.
VertexInputAttributes LoadMeshPassPolyteVertex(MeshPassPolyteVertices vertices, uint vertexIndex) {
    PolyteVertexFrame frame = LoadPolyteVertexFrame(polytePages, vertices.attributes, vertexIndex);
    if (vertices.attributes.tangentBits == 0u) {
        frame.tangent = PolyteFallbackTangent(frame.normal);
    }

    return PlaceMeshPassPolyteVertex(vertices, vertexIndex,
                                     LoadPolytePosition(polytePages, vertices.cluster, vertexIndex), frame);
}

// tangent를 담지 않은 cluster는 세 정점에서 tangent를 구한다. 그래서 한 정점만 필요해도 셋을 모두 읽는다. tangent는 옮기기
// 전의 삼각형에서 구해 저장한 것처럼 옮긴다(UE NaniteVertexFetch.ush): 옮긴 삼각형에서 구하면 늘어나거나 축마다 배율이 다른
// 자리에서 방향이 틀어진다.
MeshPassPolyteAttributes LoadMeshPassPolyteAttributes(PolyteDrawCluster draw, PolyteCluster cluster,
                                                      uint triangleIndex) {
    const MeshPassPolyteVertices vertices = OpenMeshPassPolyteVertices(draw, cluster);
    const uint3 corners = LoadPolyteTriangle(polytePages, cluster, triangleIndex);
    float3 positions[3];
    float2 uvs[3];
    PolyteVertexFrame frames[3];
    uint corner;
    [unroll]
    for (corner = 0u; corner < 3u; ++corner) {
        positions[corner] = LoadPolytePosition(polytePages, cluster, corners[corner]);
        uvs[corner] = LoadPolyteUv(polytePages, vertices.attributes, corners[corner], 0u);
        frames[corner] = LoadPolyteVertexFrame(polytePages, vertices.attributes, corners[corner]);
    }

    if (vertices.attributes.tangentBits == 0u) {
        MakePolyteTangents(positions, uvs, frames);
    }

    MeshPassPolyteAttributes result;
    [unroll]
    for (corner = 0u; corner < 3u; ++corner) {
        result.corners[corner] =
            PlaceMeshPassPolyteVertex(vertices, corners[corner], positions[corner], frames[corner]);
    }

    return result;
}

#if MATERIAL_USES_DISPLACEMENT
// 변위가 미는 쪽인 정점 법선(local)이다. 래스터와 셰이딩이 같은 값을 써야 밀린 자리가 맞는다. 스플라인 메시는 위치처럼
// 곡선을 따라 휜 법선이다.
float3 MeshPassPolyteLocalNormal(VertexInputAttributes input, GpuSceneInstance instance) {
    float3 normal = input.normal.xyz;
    if (StaticMeshBends(instance)) {
        const SplineMeshValues spline = LoadSplineMesh(instance, false);
        normal = SplineMeshDeformDirection(spline, SplineMeshSliceAtPosition(spline, input.position), normal);
    }

    return normal;
}
#endif
