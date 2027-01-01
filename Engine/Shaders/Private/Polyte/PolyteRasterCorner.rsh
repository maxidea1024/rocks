// cluster 하나를 인스턴스 하나로 그리는 VS의 정점이다(Docs/Design/Polyte 5.5.3절과 6.5.1절). 정점은 page에서 읽는다.
#pragma once

#include "/Engine/Private/Polyte/PolyteCullSide.rsh"
#include "/Engine/Private/Polyte/PolyteRaster.rsh"

struct PolyteRasterCorner {
    float4 position;
    uint triangleIndex;
    // PS가 버릴 쪽이다(PolyteIsCulledSide).
    uint side;
};

// visible은 보이는 목록의 자리, vertexId는 PolyteClusterDrawVertices 미만이다. 상태에 skipped의 bit가 있는 섹션과
// cluster에 없는 삼각형의 자리는 NaN이라 그려지지 않는다.
PolyteRasterCorner LoadPolyteRasterCorner(uint visible, uint vertexId, uint skipped) {
    const PolyteDrawCluster draw = LoadPolyteDrawCluster(visible);
    const PolyteCluster cluster = LoadPolyteCluster(polytePages, draw.place);
    PolyteRasterCorner result;
    result.position = asfloat(0x7FC00000u).xxxx;
    result.triangleIndex = vertexId / 3u;
    result.side = PolyteCullNone;
    if (result.triangleIndex < cluster.triangleCount) {
        const uint section = LoadPolyteSection(polytePages, cluster, result.triangleIndex);
        const uint state = PolyteSectionState(draw.row, draw.flags, section);
        if ((state & skipped) == 0u) {
            const uint corner = LoadPolyteTriangle(polytePages, cluster, result.triangleIndex)[vertexId % 3u];
            const PolytePose pose =
                LoadPolytePose(polyteScene, polyteSkin, polyteAttachments, draw.row, draw.attachment, cluster, false);
            const PolyteDeform deform = LoadPolyteDeform(draw.row, false);
            precise const float3 local = DeformPolytePosition(
                deform, LoadPolytePosedPosition(polytePages, polyteSkin, cluster, corner, pose));
            result.position = PolyteClipPosition(LoadPolyteTransform(draw), local);
            result.side = PolyteCullSideOf(state, draw.flags, PolyteIsFlipped(draw.row, deform, pose.mirrored));
        }
    }

    return result;
}
