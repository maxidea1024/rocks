// 머티리얼 셰이더로 Polyte 삼각형을 그리는 pass가 함께 쓰는 정점 읽기다(Docs/Design/Polyte 5.7.2절과 5.8절).
// polytePages, polyteVisibleRead, polyteBinStateRead, polyteSections를 선언하는 파라미터 묶음과 MeshPassCommon.rsh를
// 먼저 include한다.
//
// 그리기 하나가 목록 하나다: MeshDraw.instanceListOffset이 목록의 줄 번호, MeshDraw.vertexInputRecord가 셰이딩 bin
// 번호이고 instance 하나가 목록의 cluster 하나다.
//
// 보통은 머티리얼이 깊이를 정하는 섹션만 그린다. MESH_PASS_POLYTE_EVERY_SECTION이 1이면 bin의 섹션을 모두 그린다
// (목록이 PolyteListEveryBin일 때).
#pragma once

#ifndef MESH_PASS_POLYTE_EVERY_SECTION
#define MESH_PASS_POLYTE_EVERY_SECTION 0
#endif

#include "/Engine/Private/BasePass/MeshPassPolyteTriangle.rsh"
#include "/Engine/Private/Polyte/PolyteCullSide.rsh"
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
    VertexInputAttributes input;
};

// 섹션 하나의 상태다(PolyteInstance.rsh의 PolyteSectionState와 같다 — 메시 pass의 GPU Scene을 읽는다).
uint MeshPassPolyteSectionState(uint row, uint section) {
    const uint start =
        (uint)sceneResources_instanceData[row * GpuSceneInstanceFloat4Count + GpuSceneWorldOffsetFloat4].w;
    return start != 0u ? polyteSections[start - 1u + section] : 0u;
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
        const uint section = LoadPolyteSection(polytePages, cluster, index);
        const uint state = MeshPassPolyteSectionState(draw.row, section);
        if (IsMeshPassPolyteSection(state, bin)) {
            const GpuSceneInstance instance = LoadGpuSceneInstance(draw.row);
            bool flipped = (instance.flags & GpuSceneInstanceFlagNegativeDeterminant) != 0u;
            if (StaticMeshBends(instance)) {
                flipped = flipped != (SplineMeshFacingSign(LoadSplineMesh(instance, false)) < 0.0);
            }

            result.visible = true;
            result.row = draw.row;
            result.section = section;
            result.state = state;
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
