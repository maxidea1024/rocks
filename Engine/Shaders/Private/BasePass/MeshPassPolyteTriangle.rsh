// Polyte 정점 입력이 page에서 삼각형 하나의 정점 속성을 읽는 함수다(Docs/Design/Polyte 6.2.3절). 정적 메시의 정점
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
    const uint first = start - 1u - PolyteSectionDensityWords * (section + 1u);
    const uint2 words = uint2(polyteSections[first], polyteSections[first + 1u]);
    return float4(f16tof32(words.x & 0xFFFFu), f16tof32(words.x >> 16u), f16tof32(words.y & 0xFFFFu),
                  f16tof32(words.y >> 16u));
}

// tangent를 담지 않은 cluster는 세 정점에서 tangent를 구한다. 그래서 한 정점만 필요해도 셋을 모두 읽는다. 스킨 메시는 뼈로,
// 조립 메시의 부품은 붙임의 변환으로 옮긴 값이다(8.7절, 11.5.3절). tangent는 옮기기 전의 삼각형에서 구해 저장한 것처럼
// 옮긴다(UE NaniteVertexFetch.ush): 옮긴 삼각형에서 구하면 늘어나거나 축마다 배율이 다른 자리에서 방향이 틀어진다.
// 스플라인 메시는 정점 입력이 휜다(StaticMeshVertexFetch.rsh).
MeshPassPolyteAttributes LoadMeshPassPolyteAttributes(PolyteDrawCluster draw, PolyteCluster cluster,
                                                      uint triangleIndex) {
    const PolyteAttributeLayout attributes = LoadPolyteAttributeLayout(polytePages, draw.place);
    const uint3 corners = LoadPolyteTriangle(polytePages, cluster, triangleIndex);
    const PolytePose pose =
        LoadPolytePose(sceneResources_instanceData, sceneResources_skinData, polyteAttachments, draw.row,
                       draw.attachment, cluster, false);
    const PolytePose previousPose =
        LoadPolytePose(sceneResources_instanceData, sceneResources_skinData, polyteAttachments, draw.row,
                       draw.attachment, cluster, true);
    float3 positions[3];
    float3 previousPositions[3];
    float2 uvs[3];
    PolyteVertexFrame frames[3];
    uint corner;
    [unroll]
    for (corner = 0u; corner < 3u; ++corner) {
        positions[corner] = LoadPolytePosition(polytePages, cluster, corners[corner]);
        uvs[corner] = LoadPolyteUv(polytePages, attributes, corners[corner], 0u);
        frames[corner] = LoadPolyteVertexFrame(polytePages, attributes, corners[corner]);
        previousPositions[corner] = positions[corner];
    }

    if (attributes.tangentBits == 0u) {
        MakePolyteTangents(positions, uvs, frames);
    }

    if (PolytePoseMoves(pose)) {
        [unroll]
        for (corner = 0u; corner < 3u; ++corner) {
            const float3 unplaced = positions[corner];
            const PolyteSkinMatrix blend =
                LoadPolytePoseMatrix(polytePages, sceneResources_skinData, cluster, corners[corner], pose);
            positions[corner] = PolyteSkinPosition(blend, unplaced);
            previousPositions[corner] =
                PolyteSkinPosition(LoadPolytePoseMatrix(polytePages, sceneResources_skinData, cluster,
                                                        corners[corner], previousPose),
                                   unplaced);
            frames[corner].normal = PolytePoseNormal(pose, blend, frames[corner].normal);
            frames[corner].tangent = PolyteSkinDirection(blend, frames[corner].tangent);
            frames[corner].binormalSign *= pose.mirrored ? -1.0 : 1.0;
        }
    }

    MeshPassPolyteAttributes result;
    [unroll]
    for (corner = 0u; corner < 3u; ++corner) {
        VertexInputAttributes input;
        input.position = positions[corner];
        input.previousPosition = previousPositions[corner];
        input.tangent = float4(frames[corner].tangent, 1.0);
        input.normal = float4(frames[corner].normal, frames[corner].binormalSign);
        input.color = frames[corner].color;
        LoadMeshPassPolyteTexCoords(input, attributes, corners[corner], draw.row);
        result.corners[corner] = input;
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
