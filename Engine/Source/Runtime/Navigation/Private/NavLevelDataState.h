#pragma once

// 레벨 navigation 데이터 붙이기 상태다(Docs/Design/Navigation 5.5절 NV5a2 — 좌표마다 쌓기, 레벨마다
// 붙인 tile·상자, 미상주 좌표). subsystem이 Static Game·Tryout World에서 Initialize 때 만든다.
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Math/Shapes.h>
#include <Navigation/NavTileCoord.h>
#include <Navigation/NavTileData.h>
#include <Navigation/NavigationAllocator.h>
#include <Object/ObjectHandle.h>

namespace rocks::navigation {

// tile 좌표 열쇠다(x 위 32 bit, y 아래 32 bit — layer는 늘 0).
inline uint64 TileKeyOf(NavTileCoord coord) noexcept {
    return (uint64{static_cast<uint32>(coord.x)} << 32) | uint64{static_cast<uint32>(coord.y)};
}

inline NavTileCoord TileOfKey(uint64 key) noexcept {
    return NavTileCoord{static_cast<int32>(static_cast<uint32>(key >> 32)),
                        static_cast<int32>(static_cast<uint32>(key))};
}

// 좌표 쌓기의 한 항목이다. owner가 null이면 형상 빌드 tile이다. 맨 위 항목의 tile은 navmesh에 있어
// 비어 있고, 아래 항목은 떼어 둔 tile byte다(5.2절 ND21).
struct NavTileLayer {
    ObjectHandle owner;
    NavTileData tile;
};

// 레벨 하나가 agent 하나에 붙인 몫이다.
struct NavLevelAgentPart {
    NavLevelAgentPart() noexcept : tiles(NavigationAllocator()), boxes(NavigationAllocator()) {
    }

    usize agent = 0;
    // 붙인 좌표 열쇠다(쌓기에 기록된 것만 — 자리 상한을 넘어 버린 tile은 없다).
    Array<uint64> tiles;
    // 그 레벨 경계 volume 상자(World cm)와 navmesh 원점 기준 높이 범위(재배치한 값)다.
    Array<Box<double>> boxes;
    float minHeight = 0.0f;
    float maxHeight = 0.0f;
};

// 데이터가 붙은 레벨이다.
struct NavAttachedLevel {
    NavAttachedLevel() noexcept : parts(NavigationAllocator()) {
    }

    Array<NavLevelAgentPart> parts;
};

// agent 하나의 붙이기 상태다.
struct NavAgentLevelState {
    NavAgentLevelState() noexcept
        : stacks(NavigationAllocator()), unloaded(NavigationAllocator()),
          baseBounds(NavigationAllocator()) {
    }

    // 레벨 tile이 붙은 좌표의 쌓기다(뒤가 맨 위).
    HashMap<uint64, Array<NavTileLayer>> stacks;
    // 미상주 좌표다(5.2절 ND22 — 레벨과 함께 떨어지고 다른 tile로 채워지지 않은 좌표).
    HashSet<uint64> unloaded;
    // 처음 붙일 때 navmesh가 가진 형상 빌드 경계·높이다(데이터만 있는 navmesh는 없음). 경계는 이
    // 값과 붙은 레벨 상자의 합이다.
    Array<Box<double>> baseBounds;
    float baseMinHeight = 0.0f;
    float baseMaxHeight = 0.0f;
    bool hasBase = false;
    // base를 떴다(그 navmesh에 처음 붙였다).
    bool captured = false;
};

// 레벨 데이터 붙이기 상태 전체다.
struct NavLevelDataState {
    NavLevelDataState() noexcept
        : levels(NavigationAllocator()), agents(NavigationAllocator()),
          levelsWithoutData(NavigationAllocator()), levelsWithoutArea(NavigationAllocator()) {
    }

    // 데이터가 붙은 레벨이다(붙인 agent 몫이 하나도 없는 레벨은 넣지 않는다).
    HashMap<ObjectHandle, NavAttachedLevel> levels;
    Array<NavAgentLevelState> agents;
    // 쓸 데이터 없이 편입했고 아직 알리지 않은 레벨이다(5.2절 ND20 — 데이터가 붙으면 알린다).
    Array<ObjectHandle> levelsWithoutData;
    // 걷는 영역 없음 표지 데이터로 편입한 레벨이다(시작 빌드의 패키지 레벨 Warning에서 뺀다).
    HashSet<ObjectHandle> levelsWithoutArea;
};

} // namespace rocks::navigation
