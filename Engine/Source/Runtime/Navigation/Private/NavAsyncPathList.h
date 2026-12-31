#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Navigation/NavMesh.h>
#include <Navigation/NavTileJobTestHooks.h>
#include <Navigation/NavigationAllocator.h>
#include <Task/WorkerScheduler.h>
#include <World/Navigation/NavPathQuery.h>
#include <World/Navigation/NavQueryFilter.h>
#include <World/Navigation/NavigationSystem.h>

namespace rocks::navigation {

// 비동기 경로 요청 상태다(Docs/Design/Navigation 6.5절 NV6c).
enum class NavAsyncPathStage : uint8 {
    // 대기열에서 다음 넘기기를 기다린다.
    Queued,
    // worker 작업에 넘겼다(중단으로 끝나면 Queued·Done으로 돌아온다).
    Running,
    // 결과가 있어 다음 Tick 처음에 전달한다.
    Done,
};

// 비동기 경로 요청 하나다. 작업은 query·result만 쓰고 게임 스레드는 작업이 끝난 뒤에만 읽는다.
struct NavAsyncPathRequest {
    NavAsyncPathRequest() noexcept : filter(NavigationAllocator()), result(NavigationAllocator()) {
    }

    NavPathRequestId id = InvalidNavPathRequestId;
    // 요청 때 고른 지원 agent 번호다. 맵 설정이 그 agent를 끄면 agent로 다시 고른다.
    usize agentIndex = 0;
    NavAgentProperties agent;
    // 질의 사본이다(filter는 query.filter가 이 사본을 가리킨다).
    NavPathQuery query;
    NavQueryFilter filter;
    NavPathRequestDelegate onDone;
    NavPathResult result;
    NavAsyncPathStage stage = NavAsyncPathStage::Queued;
    // 전달했거나 버렸다(다음 정리에서 지운다).
    bool finished = false;
};

// worker 작업 하나다(요청 묶음 — UE PerformAsyncQueries). 작업이 끝나기(terminal) 전에는 풀지
// 않는다. completed는 몸체만 쓰고 게임 스레드는 작업이 끝난 뒤 읽는다.
struct NavAsyncPathJob {
    NavAsyncPathJob() noexcept : requests(NavigationAllocator()), navMeshes(NavigationAllocator()) {
    }

    Array<NavAsyncPathRequest*> requests;
    // 요청마다 도는 navmesh다(지원 agent navmesh나 빈 navmesh).
    Array<NavMesh*> navMeshes;
    // 중단 표지다(0·1 — 원자 값).
    uint32 stop = 0;
    usize completed = 0;
    WorkerTaskHandle handle;
    // 낼 때 잡은 시험 접점이다(없으면 nullptr).
    const NavTileJobTestHooks* hooks = nullptr;
};

// 비동기 경로 요청 목록이다(id 오름차순 — 새 요청은 뒤에 붙는다).
struct NavAsyncPathList {
    NavAsyncPathList() noexcept : requests(NavigationAllocator()) {
    }

    Array<UniquePtr<NavAsyncPathRequest>> requests;
    NavPathRequestId nextId = 1;
    // 결과를 전달하는 중이다(AbortFindPathAsync는 표지만 남긴다).
    bool delivering = false;
    // 도는 작업이다(없으면 null).
    UniquePtr<NavAsyncPathJob> job;
    // 문맥·넘기기 실패로 게임 스레드에서 돌린 것을 알렸는지다(world마다 한 번).
    bool fallbackWarned = false;
};

} // namespace rocks::navigation
