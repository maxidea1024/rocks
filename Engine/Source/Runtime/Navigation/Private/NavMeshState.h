#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Math/Shapes.h>
#include <Navigation/NavAreaTable.h>
#include <Navigation/NavDroppedLink.h>
#include <Navigation/NavMesh.h>
#include <Navigation/NavigationAllocator.h>

#include "NavBoundsTiles.h"
#include "NavBuildPlan.h"
#include "NavDetourFilter.h"
#include "NavQueryContext.h"
#include "NavTileSurface.h"

#include <DetourNavMesh.h>
#include <DetourNavMeshQuery.h>

namespace rocks {

static_assert(sizeof(dtPolyRef) == sizeof(NavPolyRef), "DT_POLYREF64 must reach every consumer");

// NavMesh 내부 상태다(Docs/Design/Navigation 3.1절). Detour navmesh와 질의 문맥을 소유한다: 게임
// 스레드 문맥(지을 때 잡는다)과 비동기 작업 문맥(첫 비동기 질의 때 게임 스레드가 잡는다 — 6.5절
// NV6c).
struct NavMesh::State {
    State() noexcept
        : bounds(NavigationAllocator()), droppedLinks(NavigationAllocator()),
          unloadedTiles(NavigationAllocator()), tileBuildNanoseconds(NavigationAllocator()),
          surfaces(NavigationAllocator()) {
    }

    ~State() {
        // 질의 문맥은 멤버 소멸이 푼다(Detour 질의 해제는 navmesh를 읽지 않는다).
        if (mesh != nullptr) {
            dtFreeNavMesh(mesh);
        }
    }

    State(const State&) = delete;
    State& operator=(const State&) = delete;

    dtNavMesh* mesh = nullptr;
    // 게임 스레드 질의 문맥이다.
    navigation::NavQueryContext context;
    // 비동기 작업 질의 문맥이다(없으면 null — 6.5절).
    UniquePtr<navigation::NavQueryContext> asyncContext;
    // navmesh 기본 filter다(지을 때 area 표로 — 3.6절).
    navigation::NavDetourFilter filter;
    // 잘못된 질의 filter Warning을 남겼는지다(navmesh마다 한 번 — AI가 프레임마다 질의한다). 두
    // 문맥이 같이 쓰므로 원자 값이다(0·1).
    uint32 filterWarningLogged = 0;
    Vec3d origin{};
    NavAgentSettings agent;
    NavMeshGenerationSettings generation;
    NavAreaTable areas;
    // 빌드 문맥이다(4.10절 NV4a2 — tile 다시 짓기가 처음 빌드와 같은 값으로 짓는다).
    navigation::NavBuildPlan plan;
    Array<Box<double>> bounds;
    // navmesh 빌드 번호다(프로세스 안 증가 값 — NavTileData가 지은 navmesh를 가린다).
    uint64 buildSerial = 0;
    // Detour navmesh 판이다(7.6절 NV7b1 — 프로세스 안 증가 값, mesh를 새로 만드는 자리마다 새 값,
    // 0은 쓰지 않는다). crowd가 교체를 알아챈다. 자리 키우기는 mesh를 바꾸지 않는다(8.6.2절).
    uint64 detourMeshSerial = 0;
    uint32 tilePoolSize = 0;
    uint32 tileCount = 0;
    uint64 version = 0;
    // 지원 agent 번호다(link agent 마스크 bit — 6.3.1절 NV6a1).
    uint32 agentIndex = 0;
    // 전체 빌드가 저장하지 못한 off-mesh link다(6.2절 ND26 — NavMesh::DroppedLinks).
    Array<NavDroppedLink> droppedLinks;
    // 미상주 tile 좌표다(5.2절 ND22 — 레벨 데이터로 붙었다가 그 레벨과 함께 떨어지고 다른 tile로
    // 채워지지 않은 좌표, 열쇠 TileKeyOf). subsystem이 붙이기·떼기 때 고치고 질의가
    // needsStreaming을 판정한다(5.7절). 자리 키우기는 상태를 두므로 남고, 새 navmesh는 빈 집합이다.
    HashSet<uint64> unloadedTiles;
    // tile마다 지은 시간(ns)이다(9.6절 — 디버그 표시, 열쇠 TileKeyOf). ROCKS_DEBUG_DRAWING이 0이면
    // 비어 있다. 레벨 데이터에서 붙은 tile은 없다.
    HashMap<uint64, uint64> tileBuildNanoseconds;
    // 형상으로 지은 좌표의 tile 표면이다(14.5절 — 열쇠 TileKeyOf). tile이 빈 좌표도 표면이 있으면
    // 든다. plan.keepSurfaces가 거짓이면 비어 있다.
    HashMap<uint64, SharedPtr<const navigation::NavTileSurface>> surfaces;
};

namespace navigation {

// 좌표에 붙은 tile의 지은 시간을 적는다. 0이면 지운다. 디버그 표시에만 쓰므로 적지 못해도 빌드는
// 성공한다(그 tile은 area 색으로 보인다).
inline void SetTileBuildTime(NavMesh::State& state, NavTileCoord coord,
                             uint64 nanoseconds) noexcept {
    const uint64 key = TileKeyOf(coord);
    if (nanoseconds == 0 || !state.tileBuildNanoseconds.InsertOrAssign(key, nanoseconds)) {
        (void)state.tileBuildNanoseconds.Erase(key);
    }
}

} // namespace navigation

// NavMesh 내부 상태 접근이다(모듈 안·시험 전용).
struct NavMeshInternal {
    static const NavMesh::State* StateOf(const NavMesh& navMesh) noexcept {
        return navMesh.state_.Get();
    }

    static NavMesh::State* MutableStateOf(NavMesh& navMesh) noexcept {
        return navMesh.state_.Get();
    }
};

} // namespace rocks
