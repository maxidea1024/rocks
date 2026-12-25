// 보이는 cluster의 인스턴스를 읽는 함수다(Docs/Design/Polyte 5.4.2절과 6.3절). polyteScene, polyteSections,
// polyteVisibleRead를 선언하는 파라미터 묶음을 먼저 include한다.
#pragma once

#include "/Engine/Private/Common/ShaderPrelude.rsh"
#include "/Engine/Private/Polyte/PolyteDrawCluster.rsh"
#include "/Engine/Private/Polyte/PolyteTransform.rsh"
#include "/Engine/Shared/GpuSceneLayout.h"
#include "/Engine/Shared/PolyteVisibilityLayout.h"

// 표시 비트(GpuSceneInstanceFlag…)다.
uint PolyteInstanceFlags(uint row) {
    return (uint)polyteScene[row * GpuSceneInstanceFloat4Count + GpuSceneCurrentPositionFloat4].w;
}

// 음수 배율이라 앞면이 도는 방향이 반대다.
bool PolyteIsFlipped(uint row) {
    return (PolyteInstanceFlags(row) & GpuSceneInstanceFlagNegativeDeterminant) != 0u;
}

// 섹션 하나의 상태 bit다. 표가 없으면 0이다.
uint PolyteSectionState(uint row, uint section) {
    const uint start = (uint)polyteScene[row * GpuSceneInstanceFloat4Count + GpuSceneWorldOffsetFloat4].w;
    return start != 0u ? polyteSections[start - 1u + section] : 0u;
}

// 고정 기능 래스터가 건너뛰는 섹션의 상태다. 숨긴 섹션은 아무도 그리지 않고, 머티리얼이 깊이를 정하는 섹션은 머티리얼
// 래스터가 그린다.
static const uint PolyteNotFixedRaster = PolyteSectionHidden | PolyteSectionMaterialRaster;

bool IsPolyteSectionFixedRaster(uint state) {
    return (state & PolyteNotFixedRaster) == 0u;
}
