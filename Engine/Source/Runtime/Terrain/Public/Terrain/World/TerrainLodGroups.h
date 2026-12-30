#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainLodGroupPlacement.h>

namespace rocks {

// 같은 LOD 그룹 키를 쓰는 지형들의 공동 격자다(Docs/Design/Terrain 3.10.2절 TND16 — UE
// FLandscapeRenderSystem::CreateResources_Internal, L/Private/LandscapeRender.cpp:725–773). 먼저
// 들어온 component가 원점·두 축·해상도를 정하고, 뒤 component는 자기 중심을 그 축에 투영해 반올림한
// 칸을 받는다. 마지막 component가 나가면 그룹을 잊는다.
//
// 사용 예(component 렌더 상태):
//   auto coord = groups.Join(key, placement);   // 렌더 값 gridCoord
//   groups.Leave(key);                          // 들어갈 때와 같은 키
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_TERRAIN_API TerrainLodGroups {
public:
    // 해상도·축이 이 값(cm)보다 다르면 그룹마다 한 번 Warning을 남긴다(UE
    // UE_KINDA_SMALL_NUMBER × 100).
    static constexpr double AxisTolerance = 0.01;

    // component 하나를 그룹 key에 넣고 격자 좌표를 돌려준다. 오류(그룹은 그대로다): key 0·길이가
    // 0이거나 유한하지 않은 축·좌표가 렌더 한계(render::TerrainMaxGridCoord) 밖 InvalidArgument,
    // 할당 실패 OutOfMemory.
    Result<IntVec2> Join(uint32 key, const TerrainLodGroupPlacement& placement) noexcept;

    // component 하나를 뺀다. 모르는 key는 무동작이다.
    void Leave(uint32 key) noexcept;

    // 모두 잊는다(World가 끝날 때).
    void Clear() noexcept {
        groups_.Clear();
    }

    // 그룹에 든 component 수다(없는 그룹은 0).
    uint32 ComponentCount(uint32 key) const noexcept;

private:
    struct Group {
        uint32 key = 0;
        TerrainLodGroupPlacement origin;
        uint32 components = 0;
        bool mismatchReported = false;
    };

    // key의 자리다(없으면 groups_.Size()).
    usize IndexOf(uint32 key) const noexcept;

    Array<Group> groups_{TerrainAllocator()};
};

} // namespace rocks
