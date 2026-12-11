#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Navigation/NavigationAllocator.h>

#include "NavDetourFilter.h"
#include "NavFilterCosts.h"

#include <DetourNavMesh.h>
#include <DetourNavMeshQuery.h>

namespace rocks::navigation {

// Detour 질의 상태 하나다(Docs/Design/Navigation 6.5절 NV6c — dtNavMeshQuery, 통로·점 버퍼, 질의
// filter 자리). 한 번에 한 스레드만 쓴다: navmesh는 게임 스레드 문맥 하나와 비동기 작업 문맥 하나를
// 가진다. 버퍼는 init 때 한 번 잡는다(통로는 maxSearchNodes개 — 통로는 방문 node 수를 넘지 않는다,
// straight path 점은 통로 + 2개).
struct NavQueryContext {
    NavQueryContext() noexcept
        : corridor(NavigationAllocator()), straightPoints(NavigationAllocator()),
          straightFlags(NavigationAllocator()), straightRefs(NavigationAllocator()) {
    }

    ~NavQueryContext() {
        if (query != nullptr) {
            dtFreeNavMeshQuery(query);
        }
    }

    NavQueryContext(const NavQueryContext&) = delete;
    NavQueryContext& operator=(const NavQueryContext&) = delete;

    // mesh에 질의를 묶고 버퍼를 잡는다. 실패하면 false다(할당 실패).
    bool Initialize(const dtNavMesh* mesh, uint32 maxSearchNodes) noexcept {
        const usize corridorSize = maxSearchNodes;
        const usize straightSize = corridorSize + 2;
        if (query == nullptr) {
            query = dtAllocNavMeshQuery();
        }

        return query != nullptr &&
               dtStatusSucceed(query->init(mesh, static_cast<int>(maxSearchNodes))) &&
               corridor.TryResize(corridorSize) && straightPoints.TryResize(straightSize * 3) &&
               straightFlags.TryResize(straightSize) && straightRefs.TryResize(straightSize);
    }

    // 같은 node 수로 다른 mesh에 다시 묶는다(자리 키우기 — Detour는 node pool이 이미 그 크기면
    // 할당하지 않는다). 실패하면 false다.
    bool Rebind(const dtNavMesh* mesh, uint32 maxSearchNodes) noexcept {
        return query != nullptr &&
               dtStatusSucceed(query->init(mesh, static_cast<int>(maxSearchNodes)));
    }

    dtNavMeshQuery* query = nullptr;
    // 덮어쓰기가 있는 질의 filter를 적용하는 자리다(질의마다 기본 비용을 복사한다 — 할당 없음).
    NavFilterCosts queryCosts;
    NavDetourFilter queryFilter;
    Array<dtPolyRef> corridor;
    Array<float> straightPoints;
    Array<unsigned char> straightFlags;
    Array<dtPolyRef> straightRefs;
};

} // namespace rocks::navigation
