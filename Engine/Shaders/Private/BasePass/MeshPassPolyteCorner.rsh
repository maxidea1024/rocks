// 머티리얼 셰이더로 Polyte 삼각형을 그리는 pass가 함께 쓰는 정점 읽기다(Docs/Design/Polyte 5.7.2절과 5.8절).
// polytePages, polyteVisibleRead, polyteBinStateRead, polyteSections를 선언하는 파라미터 묶음과 MeshPassCommon.rsh를
// 먼저 include한다.
//
// 그리기 하나가 목록 하나다: MeshDraw.instanceListOffset이 목록의 줄 번호, MeshDraw.vertexInputRecord가 셰이딩 bin
// 번호이고 instance 하나가 목록의 cluster 하나다.
#pragma once

#include "/Engine/Private/BasePass/MeshPassPolyteTriangle.rsh"
#include "/Engine/Private/Polyte/PolyteCullSide.rsh"
#include "/Engine/Private/Polyte/PolyteVisibility.rsh"
#include "/Engine/Shared/PolyteShadingLayout.h"
#include "/Engine/Shared/PolyteVisibilityLayout.h"

struct MeshPassPolyteCorner {
    // 이 bin의 것이 아니거나 숨긴 삼각형이면 거짓이고, 나머지 값은 0이다.
    bool visible;
    uint row;
    // 삼각형의 번호(PolyteSurfaceCode)와 버리는 쪽(PolyteCullSideOf)이다.
    uint2 surface;
    VertexInputAttributes input;
};

// 섹션 하나의 상태다(PolyteInstance.rsh의 PolyteSectionState와 같다 — 메시 pass의 GPU Scene을 읽는다).
uint MeshPassPolyteSectionState(uint row, uint section) {
    const uint start =
        (uint)sceneResources_instanceData[row * GpuSceneInstanceFloat4Count + GpuSceneWorldOffsetFloat4].w;
    return start != 0u ? polyteSections[start - 1u + section] : 0u;
}

MeshPassPolyteCorner LoadMeshPassPolyteCorner(uint vertexId, uint instanceId) {
    const uint bin = MeshDraw.vertexInputRecord;
    const uint list = MeshDraw.instanceListOffset;
    const uint first = polyteBinStateRead.Load((list * PolyteBinStateWords + PolyteBinStateStart) * 4u);
    const uint visible = polyteBinStateRead.Load((first + instanceId) * 4u);
    const PolyteDrawCluster draw = LoadPolyteDrawCluster(visible);
    const PolyteCluster cluster = LoadPolyteCluster(polytePages, draw.place);
    const uint index = vertexId / 3u;
    MeshPassPolyteCorner result = (MeshPassPolyteCorner)0;
    if (index < cluster.triangleCount) {
        const uint state = MeshPassPolyteSectionState(draw.row, LoadPolyteSection(polytePages, cluster, index));
        const uint shown = state & (PolyteSectionMaterialRaster | PolyteSectionHidden);
        if (shown == PolyteSectionMaterialRaster && state >> PolyteSectionBinShift == bin) {
            const uint entry = draw.row * GpuSceneInstanceFloat4Count;
            const uint flags = (uint)sceneResources_instanceData[entry + GpuSceneCurrentPositionFloat4].w;
            const bool flipped = (flags & GpuSceneInstanceFlagNegativeDeterminant) != 0u;
            result.visible = true;
            result.row = draw.row;
            result.surface =
                uint2(PolyteSurfaceCode(visible, index), PolyteCullSideOf(state, draw.flags, flipped));
            result.input = LoadMeshPassPolyteAttributes(draw.place, cluster, index).corners[vertexId % 3u];
        }
    }

    return result;
}

// 삼각형이 버려지는 위치다.
float4 MeshPassPolyteNoPosition() {
    return asfloat(0x7FC00000u).xxxx;
}
