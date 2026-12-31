// 비동기 경로 찾기다(Docs/Design/Navigation 6.5절 NV6c — UE FindPathAsync·TriggerAsyncQueries·
// PostponeAsyncQueries·DispatchAsyncQueriesResults).
#include <Navigation/NavigationWorldSubsystem.h>

#include "NavAsyncPathList.h"
#include "NavMeshAsyncQuery.h"
#include "NavigationLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Function.h>
#include <Core/Move.h>
#include <Navigation/NavTileJobTestHooks.h>
#include <Navigation/NavigationAllocator.h>
#include <Platform/Atomics.h>
#include <World/World.h>
#include <string.h>

namespace rocks {

namespace {

// id의 요청이다(id 오름차순 목록 — 없으면 null).
navigation::NavAsyncPathRequest* FindAsyncPathRequest(navigation::NavAsyncPathList& list,
                                                      NavPathRequestId id) noexcept {
    usize low = 0;
    usize high = list.requests.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (list.requests[middle]->id < id) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < list.requests.Size() && list.requests[low]->id == id ? list.requests[low].Get()
                                                                      : nullptr;
}

// worker 작업 몸체다: 질의마다 시험 hook → 중단 표지 → 질의(6.5절). 첫 질의는 중단 표지와
// 관계없이 돈다(멈춤이 잦아도 작업마다 하나는 끝난다 — UE PerformAsyncQueries와 같다).
void RunAsyncPathJob(navigation::NavAsyncPathJob& job) noexcept {
    for (usize i = 0; i < job.requests.Size(); ++i) {
        if (job.hooks != nullptr && job.hooks->beforeQuery != nullptr) {
            job.hooks->beforeQuery(job.hooks->context);
        }

        if (i > 0 && platform::AtomicLoad(&job.stop) != 0u) {
            break;
        }

        navigation::NavAsyncPathRequest& request = *job.requests[i];
        request.result = navigation::FindPathAsyncContext(*job.navMeshes[i], request.query);
        job.completed = i + 1;
    }
}

// 끝났거나 버린 요청을 지운다(작업이 없을 때).
void EraseFinishedPaths(navigation::NavAsyncPathList& list) noexcept {
    usize kept = 0;
    for (usize i = 0; i < list.requests.Size(); ++i) {
        if (!list.requests[i]->finished) {
            if (i != kept) {
                list.requests[kept] = Move(list.requests[i]);
            }

            ++kept;
        }
    }

    (void)list.requests.TryResize(kept);
}

} // namespace

NavPathRequestId NavigationWorldSubsystem::FindPathAsync(const NavPathQuery& query,
                                                         NavPathRequestDelegate onDone,
                                                         const NavAgentProperties& agent) noexcept {
    if (!asyncPaths_) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation async path request rejected: the navigation system is not "
                     "initialized");
        return InvalidNavPathRequestId;
    }

    navigation::NavAsyncPathList& list = *asyncPaths_;
    auto made = UniquePtr<navigation::NavAsyncPathRequest>::TryMake(NavigationAllocator());
    bool copied = made.IsOk();
    if (copied) {
        navigation::NavAsyncPathRequest& request = *made.Value();
        request.id = list.nextId;
        request.agentIndex = navMeshes_.IsEmpty() ? 0 : SelectAgent(agent);
        request.agent = agent;
        request.query = query;
        request.onDone = Move(onDone);
        if (query.filter != nullptr) {
            copied = request.filter.areas.TryAppend(query.filter->areas.View()).IsOk();
            request.filter.includeFlags = query.filter->includeFlags;
            request.filter.excludeFlags = query.filter->excludeFlags;
            request.query.filter = &request.filter;
        }
    }

    if (!copied || !list.requests.TryPushBack(Move(made.Value()))) {
        Log::Warning(navigation::LogNavigation,
                     "Navigation async path request rejected: out of memory");
        return InvalidNavPathRequestId;
    }

    return list.nextId++;
}

bool NavigationWorldSubsystem::AbortFindPathAsync(NavPathRequestId id) noexcept {
    if (!asyncPaths_) {
        return false;
    }

    navigation::NavAsyncPathList& list = *asyncPaths_;
    navigation::NavAsyncPathRequest* request = FindAsyncPathRequest(list, id);
    if (request == nullptr || request->finished) {
        return false;
    }

    // 표지만 남긴다(작업이 결과를 쓰는 중일 수 있다 — 지우기는 멈춘 뒤 정리).
    request->finished = true;
    if (!list.delivering && !list.job) {
        EraseFinishedPaths(list);
    }

    return true;
}

usize NavigationWorldSubsystem::PendingPathRequestCount() const noexcept {
    if (!asyncPaths_) {
        return 0;
    }

    usize count = 0;
    for (const UniquePtr<navigation::NavAsyncPathRequest>& request : asyncPaths_->requests) {
        count += request->finished ? 0u : 1u;
    }

    return count;
}

void NavigationWorldSubsystem::StopAsyncQueries() noexcept {
    if (!asyncPaths_ || !asyncPaths_->job) {
        return;
    }

    // 중단 표지를 켜면 작업은 지금 질의만 끝낸다(기다림 상한은 질의 하나). 시작 전이어도 회수하지
    // 않는다 — 첫 질의는 늘 끝나므로 멈춤이 매 Tick 와도 요청이 굶지 않는다.
    navigation::NavAsyncPathJob& job = *asyncPaths_->job;
    platform::AtomicStore(&job.stop, 1u);
    if (job.hooks != nullptr && job.hooks->onQueryStop != nullptr) {
        job.hooks->onQueryStop(job.hooks->context);
    }

    (void)job.handle.Wait();

    // 끝낸 질의는 Done, 나머지는 대기열로 돌아간다(요청 차례 그대로 — 다음 넘기기의 앞이다).
    for (usize i = 0; i < job.requests.Size(); ++i) {
        job.requests[i]->stage = i < job.completed ? navigation::NavAsyncPathStage::Done
                                                   : navigation::NavAsyncPathStage::Queued;
    }

    asyncPaths_->job.Reset();
}

void NavigationWorldSubsystem::ReselectAsyncAgents() noexcept {
    if (!asyncPaths_ || !HasNavigation()) {
        return;
    }

    for (const UniquePtr<navigation::NavAsyncPathRequest>& request : asyncPaths_->requests) {
        // 끝났지만 아직 전달하지 않은 결과는 비운 navmesh의 것이므로 다시 찾는다.
        if (!request->finished && !IsAgentEnabled(request->agentIndex)) {
            request->stage = navigation::NavAsyncPathStage::Queued;
            request->agentIndex = SelectAgent(request->agent);
        }
    }
}

void NavigationWorldSubsystem::DeliverAsyncPaths() noexcept {
    if (!asyncPaths_ || asyncPaths_->requests.IsEmpty()) {
        return;
    }

    // 요청 차례로 부른다. 부르는 동안 새 요청은 뒤에 붙고(Queued — 이 Tick 끝에 넘긴다), abort는
    // 표지만 남긴다.
    navigation::NavAsyncPathList& list = *asyncPaths_;
    list.delivering = true;
    for (usize i = 0; i < list.requests.Size(); ++i) {
        navigation::NavAsyncPathRequest& request = *list.requests[i];
        if (request.finished || request.stage != navigation::NavAsyncPathStage::Done) {
            continue;
        }

        request.finished = true;
        (void)request.onDone.ExecuteIfBound(request.id, request.result);
    }

    list.delivering = false;
    EraseFinishedPaths(list);
}

void NavigationWorldSubsystem::SubmitAsyncPaths() noexcept {
    if (!asyncPaths_ || asyncPaths_->job) {
        return;
    }

    navigation::NavAsyncPathList& list = *asyncPaths_;
    usize queued = 0;
    for (const UniquePtr<navigation::NavAsyncPathRequest>& request : list.requests) {
        queued +=
            !request->finished && request->stage == navigation::NavAsyncPathStage::Queued ? 1u : 0u;
    }

    if (queued == 0) {
        return;
    }

    // 요청마다 도는 navmesh다(그 agent navmesh가 없으면 빈 navmesh — Error 결과).
    auto navMeshFor = [this](const navigation::NavAsyncPathRequest& request) noexcept {
        return request.agentIndex < navMeshes_.Size() ? &navMeshes_[request.agentIndex] : &empty_;
    };

    WorkerScheduler* scheduler = world_ != nullptr ? world_->GcScheduler() : nullptr;
    if (scheduler != nullptr) {
        ErrorCode error = ErrorCode::None;
        auto made = UniquePtr<navigation::NavAsyncPathJob>::TryMake(NavigationAllocator());
        if (!made || !made.Value()->requests.TryReserve(queued) ||
            !made.Value()->navMeshes.TryReserve(queued)) {
            error = ErrorCode::OutOfMemory;
        }

        if (error == ErrorCode::None) {
            navigation::NavAsyncPathJob& job = *made.Value();
            for (const UniquePtr<navigation::NavAsyncPathRequest>& request : list.requests) {
                if (request->finished || request->stage != navigation::NavAsyncPathStage::Queued) {
                    continue;
                }

                NavMesh* navMesh = navMeshFor(*request);
                if (!navigation::EnsureAsyncQueryContext(*navMesh)) {
                    error = ErrorCode::OutOfMemory;
                    break;
                }

                (void)job.requests.TryPushBack(request.Get());
                (void)job.navMeshes.TryPushBack(navMesh);
            }
        }

        const navigation::NavTileJobTestHooks* hooks = navigation::TileJobHooksForTesting();
        if (error == ErrorCode::None && hooks != nullptr) {
            error = hooks->failSubmit;
        }

        if (error == ErrorCode::None) {
            navigation::NavAsyncPathJob* raw = made.Value().Get();
            raw->hooks = hooks;
            auto body = Function<void(WorkerTaskContext&)>::TryCreate(
                NavigationAllocator(),
                [raw](WorkerTaskContext&) noexcept { RunAsyncPathJob(*raw); });
            if (!body) {
                error = body.Error();
            } else if (auto task = scheduler->Submit(Move(body.Value())); task) {
                raw->handle = Move(task.Value());
                for (navigation::NavAsyncPathRequest* request : raw->requests) {
                    request->stage = navigation::NavAsyncPathStage::Running;
                }

                list.job = Move(made.Value());
                return;
            } else {
                error = task.Error();
            }
        }

        if (!list.fallbackWarned) {
            list.fallbackWarned = true;
            Log::Warning(navigation::LogNavigation,
                         "Navigation async path queries could not be handed to a worker ({Error}); "
                         "running them on the game thread (reported once per world)",
                         ErrorCodeName(error));
        } else {
            Log::Debug(navigation::LogNavigation,
                       "Navigation async path queries ran on the game thread ({Error}): {Count}",
                       ErrorCodeName(error), queued);
        }
    }

    // scheduler가 없거나 넘기지 못했으면 그 자리에서 게임 스레드 문맥으로 돈다(전달은 다음 Tick).
    for (const UniquePtr<navigation::NavAsyncPathRequest>& request : list.requests) {
        if (request->finished || request->stage != navigation::NavAsyncPathStage::Queued) {
            continue;
        }

        request->result = navMeshFor(*request)->FindPath(request->query);
        request->stage = navigation::NavAsyncPathStage::Done;
    }
}

void NavigationWorldSubsystem::ClearAsyncPaths(const char* when) noexcept {
    if (!asyncPaths_) {
        return;
    }

    StopAsyncQueries();
    navigation::NavAsyncPathList& list = *asyncPaths_;
    const usize pending = PendingPathRequestCount();
    if (pending > 0) {
        Log::Debug(navigation::LogNavigation,
                   "Navigation async path requests dropped without results at {When}: {Count}",
                   StringView(when, strlen(when)), pending);
    }

    // 전달하는 중이면(delegate 안의 EndPlay) 표지만 남긴다 — 전달이 끝나면 지운다.
    for (const UniquePtr<navigation::NavAsyncPathRequest>& request : list.requests) {
        request->finished = true;
    }

    if (!list.delivering) {
        list.requests.Clear();
    }
}

} // namespace rocks
