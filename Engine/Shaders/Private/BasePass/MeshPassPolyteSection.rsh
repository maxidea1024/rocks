// 머티리얼 셰이더로 Polyte 삼각형을 그리는 pass가 메시 pass의 GPU Scene에서 섹션과 면의 방향을 읽는 함수다(Docs/Design/Polyte
// 5.7.2절과 13.4절). polyteAttachments와 polyteSections를 선언하는 파라미터 묶음과 MeshPassCommon.rsh를 먼저 include한다.
#pragma once

#include "/Engine/Private/Polyte/PolyteDrawCluster.rsh"
#include "/Engine/Private/Polyte/PolytePose.rsh"
#include "/Engine/Shared/PolyteVisibilityLayout.h"

// 섹션 하나의 상태다(PolyteInstance.rsh의 PolyteSectionState와 같다 — 메시 pass의 GPU Scene을 읽는다).
uint MeshPassPolyteSectionState(uint row, uint clusterFlags, uint section) {
    const uint start =
        (uint)sceneResources_instanceData[row * GpuSceneInstanceFloat4Count + GpuSceneWorldOffsetFloat4].w;
    return start != 0u ? PolyteDrawnSectionState(polyteSections[start - 1u + section], clusterFlags) : 0u;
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
