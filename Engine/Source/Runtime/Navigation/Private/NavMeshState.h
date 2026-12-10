#pragma once

#include <Core/Containers/Array.h>
#include <Navigation/NavAreaTable.h>
#include <Navigation/NavMesh.h>
#include <Navigation/NavigationAllocator.h>

#include <DetourNavMesh.h>
#include <DetourNavMeshQuery.h>

namespace rocks {

static_assert(sizeof(dtPolyRef) == sizeof(NavPolyRef), "DT_POLYREF64 must reach every consumer");

// NavMesh 내부 상태다(Docs/Design/Navigation 3.1절). Detour navmesh와 게임 스레드 질의 context를
// 소유한다. 질의 버퍼는 지을 때 한 번 잡는다: 통로는 maxSearchNodes개(통로는 방문 node 수를 넘지
// 않는다), straight path 점은 통로 + 2개.
struct NavMesh::State {
    State() noexcept
        : corridor(NavigationAllocator()), straightPoints(NavigationAllocator()),
          straightFlags(NavigationAllocator()), straightRefs(NavigationAllocator()) {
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
    // NV1 기본 filter다(Detour 기본 — 모든 area 비용 1, 모든 flag 포함. area 비용 표는 NV3).
    dtQueryFilter filter;
    Vec3d origin{};
    NavAgentSettings agent;
    NavMeshGenerationSettings generation;
    NavAreaTable areas;
    uint32 tileCount = 0;
    uint64 version = 0;

    Array<dtPolyRef> corridor;
    Array<float> straightPoints;
    Array<unsigned char> straightFlags;
    Array<dtPolyRef> straightRefs;
};

// NavMesh 내부 상태 접근이다(모듈 안·시험 전용).
struct NavMeshInternal {
    static const NavMesh::State* StateOf(const NavMesh& navMesh) noexcept {
        return navMesh.state_.Get();
    }
};

} // namespace rocks
