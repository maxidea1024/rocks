// 보통 메시를 가상 그림자의 페이지에 나눠 놓는 CS들이 함께 쓰는 자원이다(Docs/Design/VirtualShadows 5.5절). 버퍼의 배치는
// Shared/VirtualShadowMeshLayout.h다.
//
// root 상수 VirtualShadowMeshes: virtualShadowMeshSizes = (인스턴스 구간의 묶음 수, (그리기, 창 크기) 자리 수, 항목의 용량,
// 풀의 가로 페이지 수), virtualShadowMeshPlaces = 입력에서 (그리기 목록, 광원, 카메라, 그리기의 틀)이 시작하는 word,
// virtualShadowMeshRuns = 입력에서 (구간, 갈래)가 시작하는 word(묶음은 0부터다), virtualShadowMeshCamera* = 화면 카메라의
// 위치 상위와 하위다. 상위의 w는 이 실행이 통계 판에서 쓰는 줄이고, 하위의 w는 0이 아니면 막는 물체의
// HZB(virtualShadowHzb — 11장)를 본다는 뜻이다.
#pragma once

#include "/Engine/Private/Common/ShaderPrelude.rsh"
#include "/Engine/Private/Common/ComputeDispatch.rsh"
#include "/Engine/Shared/VirtualShadowMeshLayout.h"
#include "/Engine/Generated/RendererShaders/VirtualShadowMeshConstants.rsh"
#include "/Engine/Generated/RendererShaders/VirtualShadowMeshParameters.rsh"

static const uint VirtualShadowMeshGroupSize = 64u;

// 적힌 항목의 수다.
uint VirtualShadowMeshItemCount() {
    return min(virtualShadowMeshState.Load(VirtualShadowMeshStateItems * 4u),
               VirtualShadowMeshes.virtualShadowMeshSizes.z);
}
