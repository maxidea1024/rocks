// 깊이만 그리는 view의 고정 기능 칸이 함께 쓰는 정점 읽기다(Docs/Design/Polyte 5.8절). 파라미터 묶음
// PolyteListDrawParameters, 상수 PolyteListDrawConstants, ViewConstants를 먼저 include한다.
//
// 그리기 하나가 목록 하나이고 instance 하나가 목록의 cluster 하나다. root 상수 PolyteListDraw의
// polyteListDrawControl.x가 목록의 줄 번호다.
#pragma once

#include "/Engine/Private/Polyte/PolyteCullSide.rsh"
#include "/Engine/Private/Polyte/PolyteDeform.rsh"
#include "/Engine/Private/Polyte/PolyteInstance.rsh"
#include "/Engine/Private/Polyte/PolytePage.rsh"
#include "/Engine/Private/Polyte/PolytePose.rsh"
#include "/Engine/Shared/PolyteShadingLayout.h"

struct PolyteListCorner {
    // 이 칸의 것이 아니거나 숨긴 삼각형이면 거짓이고, 나머지 값은 0이다.
    bool visible;
    uint row;
    // 삼각형의 섹션 번호와 그 상태(PolyteSections)다.
    uint section;
    uint state;
    // 버리는 쪽이다(PolyteCullSideOf).
    uint side;
    float3 translatedWorldPosition;
};

// 머티리얼이 깊이를 정하는 섹션이라도 이 pass에 머티리얼 셰이더가 없으면 polyteBinRemap이 0이고 여기서 그린다.
bool IsPolyteListSection(uint state) {
    const bool material = (state & PolyteSectionMaterialRaster) != 0u;
    const bool fixedColumn = !material || polyteBinRemap[state >> PolyteSectionBinShift] == 0u;
    return (state & PolyteSectionHidden) == 0u && fixedColumn;
}

PolyteListCorner LoadPolyteListCorner(uint vertexId, uint instanceId) {
    const uint list = PolyteListDraw.polyteListDrawControl.x;
    const uint first = polyteBinStateRead.Load((list * PolyteBinStateWords + PolyteBinStateStart) * 4u);
    const PolyteDrawCluster draw = LoadPolyteDrawCluster(polyteBinStateRead.Load((first + instanceId) * 4u));
    const PolyteCluster cluster = LoadPolyteCluster(polytePages, draw.place);
    const uint index = vertexId / 3u;
    PolyteListCorner result = (PolyteListCorner)0;
    if (index < cluster.triangleCount) {
        const uint section = LoadPolyteSection(polytePages, cluster, index);
        const uint state = PolyteSectionState(draw.row, section);
        if (IsPolyteListSection(state)) {
            const uint corner = LoadPolyteTriangle(polytePages, cluster, index)[vertexId % 3u];
            const PolyteTransform transform =
                MakePolyteTransform(draw.row, GpuSceneCurrentPositionFloat4, GpuSceneCurrentMatrixFloat4,
                                    cameraPositionHigh, cameraPositionLow, (float4x4)0);
            const PolyteDeform deform = LoadPolyteDeform(draw.row, false);
            const PolytePose pose =
                LoadPolytePose(polyteScene, polyteSkin, polyteAttachments, draw.row, draw.attachment, cluster, false);
            precise const float3 local = DeformPolytePosition(
                deform, LoadPolytePosedPosition(polytePages, polyteSkin, cluster, corner, pose));
            result.visible = true;
            result.row = draw.row;
            result.section = section;
            result.state = state;
            result.side = PolyteCullSideOf(state, draw.flags, PolyteIsFlipped(draw.row, deform, pose.mirrored));
            result.translatedWorldPosition = PolyteTranslatedPosition(transform, local);
        }
    }

    return result;
}

// 삼각형이 버려지는 위치다.
float4 PolyteListNoPosition() {
    return asfloat(0x7FC00000u).xxxx;
}
