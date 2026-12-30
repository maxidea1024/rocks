// 경로 관찰·무효화·다시 찾기다(Docs/Design/Navigation 6.4절 NV6b — UE FNavigationPath 관찰자,
// InvalidateAffectedPaths·자동 다시 찾기).
#include <Navigation/NavigationWorldSubsystem.h>

#include "NavPathWatchList.h"
#include "NavigationLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Navigation/NavTileJobTestHooks.h>
#include <Navigation/NavigationAllocator.h>
#include <string.h>

namespace rocks {

namespace {

// 부를 사건 하나다(결과는 Repathed·RepathFailed만).
struct NavPathWatchEvent {
    NavPathWatchId id = InvalidNavPathWatchId;
    NavPathEvent event = NavPathEvent::Invalidated;
    UniquePtr<NavPathResult> result;
};

// id의 관찰이다(id 오름차순 목록 — 없으면 null).
navigation::NavPathWatch* FindPathWatch(navigation::NavPathWatchList& list,
                                        NavPathWatchId id) noexcept {
    usize low = 0;
    usize high = list.watches.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (list.watches[middle]->id < id) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < list.watches.Size() && list.watches[low]->id == id ? list.watches[low].Get()
                                                                    : nullptr;
}

// 통로 다각형이 모두 살아 있는지다(빌드 번호가 다르면 모두 죽었다). 칠하기로 닫힌 smart link
// 다각형(off-mesh flags 0)도 죽은 것으로 본다 — ref는 그대로라 salt로는 모른다(6.11절 ND47).
bool PathWatchAlive(const navigation::NavPathWatch& watch, const NavMesh& navMesh) noexcept {
    if (!navMesh.IsValid() || navMesh.BuildSerial() != watch.buildSerial) {
        return false;
    }

    for (const NavPolyRef ref : watch.corridor) {
        if (!navMesh.IsValidPolyRef(ref) || navMesh.IsClosedLinkPoly(ref)) {
            return false;
        }
    }

    return true;
}

// 한 Tick 다시 찾기 상한이다(시험 접점이 0이 아니면 그 값).
usize RepathLimit() noexcept {
    const navigation::NavTileJobTestHooks* hooks = navigation::TileJobHooksForTesting();
    return hooks != nullptr && hooks->maxRepathsPerTick != 0
               ? static_cast<usize>(hooks->maxRepathsPerTick)
               : navigation::NavMaxRepathsPerTick;
}

} // namespace

NavPathWatchId NavigationWorldSubsystem::WatchPath(const NavPath& path,
                                                   NavPathWatchDelegate onEvent,
                                                   const NavPathQuery* repath) noexcept {
    if (!watches_ || path.agentIndex >= navMeshes_.Size() ||
        !navMeshes_[path.agentIndex].IsValid()) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation path watch rejected: supported agent {Agent} has no navmesh",
                     path.agentIndex);
        return InvalidNavPathWatchId;
    }

    // 빈 통로는 실패한 FindPath 결과다(빌드 번호가 바뀌기 전에는 무효화되지 않는다).
    if (path.corridor.IsEmpty()) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation path watch rejected: the path has no polygon corridor (a failed "
                     "FindPath result)");
        return InvalidNavPathWatchId;
    }

    auto made = UniquePtr<navigation::NavPathWatch>::TryMake(NavigationAllocator());
    bool copied = made.IsOk();
    if (copied) {
        navigation::NavPathWatch& watch = *made.Value();
        watch.agentIndex = path.agentIndex;
        watch.buildSerial = path.navMeshBuildSerial;
        watch.onEvent = Move(onEvent);
        copied = watch.corridor.TryAppend(path.corridor.View()).IsOk();
        if (copied && repath != nullptr) {
            watch.hasRepath = true;
            watch.query = *repath;
            if (repath->filter != nullptr) {
                copied = watch.filter.areas.TryAppend(repath->filter->areas.View()).IsOk();
                watch.filter.includeFlags = repath->filter->includeFlags;
                watch.filter.excludeFlags = repath->filter->excludeFlags;
                watch.query.filter = &watch.filter;
            }
        }
    }

    navigation::NavPathWatchList& list = *watches_;
    const NavPathWatchId id = list.nextId;
    if (copied) {
        made.Value()->id = id;
    }

    if (!copied || !list.watches.TryPushBack(Move(made.Value()))) {
        Log::Warning(navigation::LogNavigation, "Navigation path watch rejected: out of memory");
        return InvalidNavPathWatchId;
    }

    ++list.nextId;
    return id;
}

bool NavigationWorldSubsystem::UnwatchPath(NavPathWatchId id) noexcept {
    if (!watches_) {
        return false;
    }

    navigation::NavPathWatchList& list = *watches_;
    navigation::NavPathWatch* watch = FindPathWatch(list, id);
    if (watch == nullptr || watch->removed || watch->ended) {
        return false;
    }

    // 사건을 부르는 중이면 표지만 남긴다(부르는 delegate가 그 관찰의 것일 수 있다).
    if (list.delivering) {
        watch->removed = true;
        return true;
    }

    for (usize i = 0; i < list.watches.Size(); ++i) {
        if (list.watches[i]->id == id) {
            (void)list.watches.TryRemoveAt(i);
            break;
        }
    }

    return true;
}

bool NavigationWorldSubsystem::SetWatchedPathStart(NavPathWatchId id, const Vec3d& start) noexcept {
    navigation::NavPathWatch* watch = watches_ ? FindPathWatch(*watches_, id) : nullptr;
    if (watch == nullptr || watch->removed || watch->ended || !watch->hasRepath) {
        return false;
    }

    watch->query.start = start;
    return true;
}

bool NavigationWorldSubsystem::SetWatchedPathEnd(NavPathWatchId id, const Vec3d& end) noexcept {
    navigation::NavPathWatch* watch = watches_ ? FindPathWatch(*watches_, id) : nullptr;
    if (watch == nullptr || watch->removed || watch->ended || !watch->hasRepath) {
        return false;
    }

    watch->query.end = end;
    return true;
}

usize NavigationWorldSubsystem::WatchedPathCount() const noexcept {
    return watches_ ? watches_->watches.Size() : 0;
}

void NavigationWorldSubsystem::CheckWatchedPaths() noexcept {
    if (!watches_ || watches_->watches.IsEmpty()) {
        return;
    }

    // 사건·대기 줄 자리를 미리 잡는다(관찰마다 사건 둘까지, 대기 줄은 관찰마다 한 번 — 넣기가
    // 실패하지 않아 사건을 잃지 않는다, 6.4절 개정 57).
    navigation::NavPathWatchList& list = *watches_;
    Array<NavPathWatchEvent> events(NavigationAllocator());
    if (!events.TryReserve(list.watches.Size() * 2) ||
        !list.repathQueue.TryReserve(list.repathQueue.Size() + list.watches.Size())) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation path watches are not checked this tick (OutOfMemory); retrying on "
                     "the next tick");
        return;
    }

    // 죽은 관찰은 그 Tick에 Invalidated다. 다시 찾기 질의가 있으면 대기 줄 뒤에 넣는다.
    for (const UniquePtr<navigation::NavPathWatch>& owned : list.watches) {
        navigation::NavPathWatch& watch = *owned;
        if (watch.ended || watch.removed || watch.repathPending) {
            continue;
        }

        NavMesh* navMesh =
            watch.agentIndex < navMeshes_.Size() ? &navMeshes_[watch.agentIndex] : nullptr;
        const uint64 version = navMesh != nullptr ? navMesh->Version() : 0;
        const uint64 serial = navMesh != nullptr ? navMesh->BuildSerial() : 0;
        if (watch.checked && watch.checkedVersion == version && watch.checkedSerial == serial) {
            continue;
        }

        if (navMesh != nullptr && PathWatchAlive(watch, *navMesh)) {
            watch.checked = true;
            watch.checkedVersion = version;
            watch.checkedSerial = serial;
            continue;
        }

        (void)events.TryPushBack(NavPathWatchEvent{watch.id, NavPathEvent::Invalidated, {}});
        if (!watch.hasRepath) {
            watch.ended = true;
            continue;
        }

        watch.repathPending = true;
        (void)list.repathQueue.TryPushBack(watch.id);
    }

    // 다시 찾기는 대기 줄 앞에서부터 상한까지다. 할당 실패는 그 관찰을 줄에 남겨 다음 Tick이다.
    const usize limit = RepathLimit();
    usize consumed = 0;
    usize repaths = 0;
    bool retrying = false;
    while (consumed < list.repathQueue.Size() && repaths < limit) {
        navigation::NavPathWatch* watch = FindPathWatch(list, list.repathQueue[consumed]);
        if (watch == nullptr || watch->ended || watch->removed || !watch->repathPending) {
            ++consumed;
            continue;
        }

        ++repaths;
        auto result =
            UniquePtr<NavPathResult>::TryMake(NavigationAllocator(), NavigationAllocator());
        if (!result) {
            retrying = true;
            break;
        }

        NavMesh* navMesh =
            watch->agentIndex < navMeshes_.Size() ? &navMeshes_[watch->agentIndex] : nullptr;
        if (navMesh != nullptr) {
            *result.Value() = navMesh->FindPath(watch->query);
        } else {
            result.Value()->result = NavQueryResult::Error;
        }

        NavPathEvent outcome = NavPathEvent::RepathFailed;
        if (result.Value()->result == NavQueryResult::Success) {
            Array<NavPolyRef> corridor(NavigationAllocator());
            if (!corridor.TryAppend(result.Value()->path.corridor.View())) {
                retrying = true;
                break;
            }

            watch->corridor = Move(corridor);
            watch->buildSerial = result.Value()->path.navMeshBuildSerial;
            watch->checked = true;
            watch->checkedVersion = navMesh->Version();
            watch->checkedSerial = navMesh->BuildSerial();
            outcome = NavPathEvent::Repathed;
        }

        watch->repathPending = false;
        watch->ended = outcome == NavPathEvent::RepathFailed;
        (void)events.TryPushBack(NavPathWatchEvent{watch->id, outcome, Move(result.Value())});
        ++consumed;
    }

    (void)list.repathQueue.TryRemoveAt(0, consumed);
    if (retrying) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation path repath ran out of memory; {Count} watched paths are repathed "
                     "on the next tick",
                     list.repathQueue.Size());
    } else if (!list.repathQueue.IsEmpty()) {
        Log::Warning(navigation::LogNavigation,
                     "{Count} watched navigation paths wait for a repath (at most {Limit} per "
                     "tick); they are repathed on the next tick",
                     list.repathQueue.Size(), limit);
    }

    // 사건을 차례로 부른다. 끝낸 관찰의 남은 사건은 부르지 않는다. 새 관찰은 다음 Tick부터 본다.
    list.delivering = true;
    for (NavPathWatchEvent& event : events) {
        navigation::NavPathWatch* watch = FindPathWatch(list, event.id);
        if (watch == nullptr || watch->removed) {
            continue;
        }

        (void)watch->onEvent.ExecuteIfBound(event.id, event.event, event.result.Get());
    }

    list.delivering = false;
    for (usize i = list.watches.Size(); i > 0; --i) {
        const navigation::NavPathWatch& watch = *list.watches[i - 1];
        if (watch.ended || watch.removed) {
            (void)list.watches.TryRemoveAt(i - 1);
        }
    }

    if (list.watches.IsEmpty()) {
        list.repathQueue.Clear();
    }
}

void NavigationWorldSubsystem::ClearWatchedPaths(const char* when) noexcept {
    if (!watches_ || watches_->watches.IsEmpty()) {
        return;
    }

    Log::Debug(navigation::LogNavigation,
               "Navigation path watches cleared without events at {When}: {Count}",
               StringView(when, strlen(when)), watches_->watches.Size());
    // 사건을 부르는 중이면(delegate 안의 EndPlay) 표지만 남긴다 — 부르는 delegate가 그 관찰의
    // 것이다. 부르기가 끝나면 지운다.
    if (watches_->delivering) {
        for (const UniquePtr<navigation::NavPathWatch>& watch : watches_->watches) {
            watch->removed = true;
        }

        return;
    }

    watches_->watches.Clear();
    watches_->repathQueue.Clear();
}

} // namespace rocks
