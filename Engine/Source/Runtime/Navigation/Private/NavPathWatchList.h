#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Navigation/NavigationAllocator.h>
#include <World/Navigation/NavPathQuery.h>
#include <World/Navigation/NavQueryFilter.h>
#include <World/Navigation/NavigationSystem.h>

namespace rocks::navigation {

// 한 Tick에 다시 찾는 관찰 상한이다(Docs/Design/Navigation 6.4절 ND30 — UE와 같은 1000). 넘은
// 관찰은 대기 줄에 남아 다음 Tick 앞자리다.
inline constexpr usize NavMaxRepathsPerTick = 1000;

// 관찰한 경로 하나다(6.4절 NV6b).
struct NavPathWatch {
    NavPathWatch() noexcept : corridor(NavigationAllocator()), filter(NavigationAllocator()) {
    }

    NavPathWatchId id = InvalidNavPathWatchId;
    uint32 agentIndex = 0;
    // 통로를 찾은 navmesh 빌드 번호다(다르면 통로 전체가 죽었다).
    uint64 buildSerial = 0;
    Array<NavPolyRef> corridor;
    NavPathWatchDelegate onEvent;
    // 다시 찾기 질의다(hasRepath — filter는 query.filter가 이 사본을 가리킨다).
    bool hasRepath = false;
    NavPathQuery query;
    NavQueryFilter filter;
    // 지난 확인의 navmesh 판·빌드 번호다(checked가 거짓이면 판과 관계없이 본다).
    bool checked = false;
    uint64 checkedVersion = 0;
    uint64 checkedSerial = 0;
    // Invalidated를 알렸고 다시 찾기 대기 줄에 있다(그동안 다시 무효화를 알리지 않는다).
    bool repathPending = false;
    // 관찰이 끝났다(Invalidated·RepathFailed — 사건을 다 부른 뒤 지운다).
    bool ended = false;
    // 사건을 부르는 동안 UnwatchPath로 끝냈다(남은 사건을 부르지 않는다).
    bool removed = false;
};

// 관찰 목록이다(id 오름차순 — 새 관찰은 뒤에 붙는다).
struct NavPathWatchList {
    NavPathWatchList() noexcept
        : watches(NavigationAllocator()), repathQueue(NavigationAllocator()) {
    }

    Array<UniquePtr<NavPathWatch>> watches;
    // 다시 찾기 대기 줄이다(FIFO — UE RepathRequests). 지운 관찰의 id는 앞에 닿을 때 버린다.
    Array<NavPathWatchId> repathQueue;
    NavPathWatchId nextId = 1;
    // 사건을 부르는 중이다(UnwatchPath는 표지만 남기고 끝에 지운다).
    bool delivering = false;
};

} // namespace rocks::navigation
