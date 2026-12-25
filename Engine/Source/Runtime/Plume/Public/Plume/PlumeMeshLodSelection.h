#pragma once

#include <Base/Types.h>

namespace rocks {

// 풀린 메시 원소의 LOD 고르기 방식이다(PlumeMeshEntry.lodSelection — Docs/Design/Plume/
// 10-Renderers/10.17-Pu7dMeshPrep.ko.md 10.17.6절 표).
enum class PlumeMeshLodSelection : uint8 {
    // LOD 하나(firstLod)로 모든 입자를 그린다(LodLevel·LodBias).
    Fixed = 0,
    // 컴포넌트 경계 화면 크기로 [firstLod, firstLod + lodCount)에서 하나를 고른다.
    ObjectBounds = 1,
    // 컴포넌트 원점 거리로 고른다.
    ObjectOrigin = 2,
    // 입자마다 고른다(perParticleOpenEnds — 첫 LOD 위·마지막 LOD 아래 경계 없음).
    PerParticle = 3,
};

} // namespace rocks
