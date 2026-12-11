#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashSet.h>
#include <Core/Math/Shapes.h>
#include <Navigation/NavAreaTable.h>
#include <Navigation/NavDroppedLink.h>
#include <Navigation/NavMesh.h>
#include <Navigation/NavigationAllocator.h>

#include "NavBuildPlan.h"
#include "NavDetourFilter.h"

#include <DetourNavMesh.h>
#include <DetourNavMeshQuery.h>

namespace rocks {

static_assert(sizeof(dtPolyRef) == sizeof(NavPolyRef), "DT_POLYREF64 must reach every consumer");

// NavMesh 내부 상태다(Docs/Design/Navigation 3.1절). Detour navmesh와 게임 스레드 질의 context를
// 소유한다. 질의 버퍼는 지을 때 한 번 잡는다: 통로는 maxSearchNodes개(통로는 방문 node 수를 넘지
// 않는다), straight path 점은 통로 + 2개.
struct NavMesh::State {
    State() noexcept
        : bounds(NavigationAllocator()), droppedLinks(NavigationAllocator()),
          corridor(NavigationAllocator()), straightPoints(NavigationAllocator()),
          straightFlags(NavigationAllocator()), straightRefs(NavigationAllocator()),
          unloadedTiles(NavigationAllocator()) {
    }

    ~State() {
        if (query != nullptr) {
            dtFreeNavMeshQuery(query);
        }

        if (mesh != nullptr) {
            dtFreeNavMesh(mesh);
        }
    }

    State(const State&) = delete;
    State& operator=(const State&) = delete;

    dtNavMesh* mesh = nullptr;
    dtNavMeshQuery* query = nullptr;
    // navmesh 기본 filter다(지을 때 area 표로 — 3.6절).
    navigation::NavDetourFilter filter;
    // 덮어쓰기가 있는 질의 filter를 적용하는 자리다(질의마다 기본 비용을 복사한다 — 할당 없음).
    // 질의는 한 스레드 계약이라 navmesh에 하나다(NV6 비동기 질의는 질의마다 따로 둔다).
    navigation::NavFilterCosts queryCosts;
    navigation::NavDetourFilter queryFilter;
    // 잘못된 질의 filter Warning을 남겼는지다(navmesh마다 한 번 — AI가 프레임마다 질의한다).
    bool filterWarningLogged = false;
    Vec3d origin{};
    NavAgentSettings agent;
    NavMeshGenerationSettings generation;
    NavAreaTable areas;
    // 빌드 문맥이다(4.10절 NV4a2 — tile 다시 짓기가 처음 빌드와 같은 값으로 짓는다).
    navigation::NavBuildPlan plan;
    Array<Box<double>> bounds;
    // navmesh 빌드 번호다(프로세스 안 증가 값 — NavTileData가 지은 navmesh를 가린다).
    uint64 buildSerial = 0;
    uint32 tilePoolSize = 0;
    uint32 tileCount = 0;
    uint64 version = 0;
    // 지원 agent 번호다(link agent 마스크 bit — 6.3.1절 NV6a1).
    uint32 agentIndex = 0;
    // 전체 빌드가 저장하지 못한 off-mesh link다(6.2절 ND26 — NavMesh::DroppedLinks).
    Array<NavDroppedLink> droppedLinks;

    Array<dtPolyRef> corridor;
    Array<float> straightPoints;
    Array<unsigned char> straightFlags;
    Array<dtPolyRef> straightRefs;
    // 미상주 tile 좌표다(5.2절 ND22 — 레벨 데이터로 붙었다가 그 레벨과 함께 떨어지고 다른 tile로
    // 채워지지 않은 좌표, 열쇠 TileKeyOf). subsystem이 붙이기·떼기 때 고치고 질의가
    // needsStreaming을 판정한다(5.7절). 자리 키우기는 상태를 두므로 남고, 새 navmesh는 빈 집합이다.
    HashSet<uint64> unloadedTiles;
};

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
