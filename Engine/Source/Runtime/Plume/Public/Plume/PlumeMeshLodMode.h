#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 메시 입자 LOD 고르기 방식이다(UE ENiagaraMeshLODMode —
// Docs/Design/Plume/10-Renderers/10.14-Pu7RibbonMeshLight.ko.md 10.14.2절).
ROCKS_ENUM()
enum class PlumeMeshLodMode : uint8 {
    // lodLevel로 모든 입자를 그린다(그 LOD가 없으면 다음 낮은 LOD).
    LodLevel = 0,
    // 플랫폼 최고 LOD + lodBias로 모든 입자를 그린다(없으면 다음 낮은 LOD).
    LodBias = 1,
    // 컴포넌트 경계의 화면 크기로 LOD 하나를 정해 모든 입자에 쓴다.
    ByComponentBounds = 2,
    // 컴포넌트 원점에 입자 하나가 있는 것처럼 LOD를 정한다(같은 변환의 정적 메시와 같음).
    ComponentOrigin = 3,
    // 입자마다 위치와 메시 구 경계로 LOD를 정한다(LOD마다 dispatch·그리기).
    PerParticle = 4,
};

} // namespace rocks
