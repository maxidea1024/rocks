// Polyte 정점 입력이 page에서 삼각형 하나의 정점 속성을 읽는 함수다(Docs/Design/Polyte 6.2.3절). 정적 메시의 정점
// 버퍼에서 읽은 것과 같은 VertexInputAttributes를 준다. polytePages와 polyteVisibleRead를 선언하는 파라미터 묶음과
// 정점 입력을 먼저 include한다.
#pragma once

#include "/Engine/Private/Polyte/PolyteAttributes.rsh"
#include "/Engine/Private/Polyte/PolyteDrawCluster.rsh"
#include "/Engine/Private/Polyte/PolytePage.rsh"

struct MeshPassPolyteAttributes {
    VertexInputAttributes corners[3];
};

// tangent를 담지 않은 cluster는 세 정점에서 tangent를 구한다. 그래서 한 정점만 필요해도 셋을 모두 읽는다.
MeshPassPolyteAttributes LoadMeshPassPolyteAttributes(PolyteDrawCluster draw, PolyteCluster cluster,
                                                      uint triangleIndex) {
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

#if STATIC_MESH_LIGHTMAP_TEXCOORD
    const uint lightmapChannel = GpuSceneLightmapTexCoordIndex(draw.row);
#endif
    MeshPassPolyteAttributes result;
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
#if STATIC_MESH_LIGHTMAP_TEXCOORD
        // 정적 메시는 채널이 든 쌍에서 홀짝으로 고른다(GetVertexInputLightmapMeshUv). 어느 쪽을 골라도 같은 값이다.
        input.lightmapTexCoordPair =
            LoadPolyteUv(polytePages, attributes, corners[corner], lightmapChannel).xyxy;
#endif
        result.corners[corner] = input;
    }

    return result;
}
