#pragma once

// 레벨 navigation 데이터 저장·로드 시험의 navigation 접점 대역이다(Docs/Design/Navigation 5.6절):
// ExportLevelData는 정해 둔 결과와 byte를 돌려주고, OnLevelAdopting은 받은 byte를 기록한다. 질의는
// 쓰지 않는다(NotFound·빈 결과).
#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SystemAllocator.h>
#include <World/Navigation/NavigationSystem.h>

namespace rocks::level_navigation_test {

class RecordingNavigation final : public NavigationSystem {
public:
    RecordingNavigation() noexcept
        : exportBytes(allocator), exportExcluded(allocator), adopted(allocator),
          refreshed(allocator) {
    }

    NavPathResult FindPath(const NavPathQuery&, const NavAgentProperties&) noexcept override {
        return NavPathResult(allocator);
    }

    Result<NavLocation> ProjectPoint(const Vec3d&, const Optional<Vec3d>&,
                                     const NavAgentProperties&,
                                     const NavQueryFilter*) noexcept override {
        return Result<NavLocation>::Failure(ErrorCode::NotFound);
    }

    NavRaycastResult Raycast(const Vec3d&, const Vec3d&, const NavAgentProperties&,
                             const NavQueryFilter*) noexcept override {
        return {};
    }

    Result<NavLocation> RandomReachablePointInRadius(const Vec3d&, double, RandomStream&,
                                                     const NavAgentProperties&,
                                                     const NavQueryFilter*) noexcept override {
        return Result<NavLocation>::Failure(ErrorCode::NotFound);
    }

    Result<NavLocation> RandomPointInNavigableRadius(const Vec3d&, double, RandomStream&,
                                                     const NavAgentProperties&,
                                                     const NavQueryFilter*) noexcept override {
        return Result<NavLocation>::Failure(ErrorCode::NotFound);
    }

    Result<Vec3d> PolyCenter(uint32, NavPolyRef) noexcept override {
        return Result<Vec3d>::Failure(ErrorCode::NotReady);
    }

    bool LinkEndPoints(uint32, NavPolyRef, Vec3d&, Vec3d&) noexcept override {
        return false;
    }

    Result<Vec3d> ClosestPointOnPoly(uint32, NavPolyRef, const Vec3d&) noexcept override {
        return Result<Vec3d>::Failure(ErrorCode::NotReady);
    }

    NavPathWatchId WatchPath(const NavPath&, NavPathWatchDelegate,
                             const NavPathQuery*) noexcept override {
        return InvalidNavPathWatchId;
    }

    bool UnwatchPath(NavPathWatchId) noexcept override {
        return false;
    }

    bool SetWatchedPathStart(NavPathWatchId, const Vec3d&) noexcept override {
        return false;
    }

    bool SetWatchedPathEnd(NavPathWatchId, const Vec3d&) noexcept override {
        return false;
    }

    Result<double> HeuristicScale(const NavAgentProperties&,
                                  const NavQueryFilter*) noexcept override {
        return Result<double>::Failure(ErrorCode::NotReady);
    }

    NavPathRequestId FindPathAsync(const NavPathQuery&, NavPathRequestDelegate,
                                   const NavAgentProperties&) noexcept override {
        return InvalidNavPathRequestId;
    }

    bool AbortFindPathAsync(NavPathRequestId) noexcept override {
        return false;
    }

    bool HasNavigation() const noexcept override {
        return hasNavigation;
    }

    void OnNavigationElementChanged(PrimitiveComponent&, NavElementChange) noexcept override {
    }

    void OnLevelAdopting(ObjectHandle, LevelNavigationData& data) noexcept override {
        ++adoptions;
        adopted.Clear();
        (void)adopted.TryAppend(data.Bytes());
        adoptedOutdated = data.IsOutdated();
    }

    // exportError가 None이 아니면 그 오류, 아니면 exportBytes와 exportPending을 돌려준다.
    Result<uint32> ExportLevelData(ObjectHandle, Span<const ObjectHandle> excludedActors,
                                   Array<uint8>& out) noexcept override {
        ++exports;
        finishesBeforeExport = finishes;
        out.Clear();
        exportExcluded.Clear();
        if (!exportExcluded.TryAppend(excludedActors)) {
            return Result<uint32>::Failure(ErrorCode::OutOfMemory);
        }

        if (exportError != ErrorCode::None) {
            return Result<uint32>::Failure(exportError);
        }

        if (!out.TryAppend(exportBytes.View())) {
            return Result<uint32>::Failure(ErrorCode::OutOfMemory);
        }

        return Result<uint32>::Success(exportPending);
    }

#if ROCKS_WITH_EDITOR_DATA
    void RefreshStoredActors(ObjectHandle, Span<const ObjectHandle> actors) noexcept override {
        ++refreshes;
        refreshed.Clear();
        (void)refreshed.TryAppend(actors);
    }

    NavigationBuildStatus BuildStatus() const noexcept override {
        return status;
    }

    // requestError가 None이 아니면 그 오류다. 아니면 짓는 중으로 둔다. 끝내는 것은 시험이 status로
    // 한다.
    Result<void> RequestBuild() noexcept override {
        ++requests;
        if (requestError != ErrorCode::None) {
            return Result<void>::Failure(requestError);
        }

        status.building = true;
        return Result<void>::Success();
    }

    void CancelBuild() noexcept override {
        ++cancels;
        status.building = false;
        status.cancelled = true;
    }

    void SetAutoUpdate(bool enabled) noexcept override {
        autoUpdate = enabled;
    }

    void SetBuildPaused(bool isPaused) noexcept override {
        paused = isPaused;
    }

    bool FinishBuild(uint32 milliseconds) noexcept override {
        ++finishes;
        finishMilliseconds = milliseconds;
        if (finishesRequest) {
            status = NavigationBuildStatus{};
        }

        return !status.pending;
    }

    NavigationBuildStatus status;
    // FinishBuild가 남은 일을 다 한다(요청한 짓기도 끝난다).
    bool finishesRequest = false;
    ErrorCode requestError = ErrorCode::None;
    uint32 requests = 0;
    uint32 cancels = 0;
    bool autoUpdate = true;
    bool paused = false;
#endif

    SystemAllocator allocator;
    bool hasNavigation = true;
    Array<uint8> exportBytes;
    ErrorCode exportError = ErrorCode::None;
    uint32 exportPending = 0;
    uint32 exports = 0;
    // 남은 tile을 지으라고 한 수와 마지막 시간 한도(ms), 마지막 내보내기 앞의 그 수다.
    uint32 finishes = 0;
    uint32 finishMilliseconds = 0;
    uint32 finishesBeforeExport = 0;
    // 마지막 내보내기가 뺄 Actor로 받은 목록이다.
    Array<ObjectHandle> exportExcluded;
    // 마지막 편입이 받은 byte와 편입 수다.
    Array<uint8> adopted;
    uint32 adoptions = 0;
    bool adoptedOutdated = false;
    // 레벨을 연 쪽이 저장한 데이터에 들지 않았다고 알린 Actor와 알린 수다.
    Array<ObjectHandle> refreshed;
    uint32 refreshes = 0;
};

} // namespace rocks::level_navigation_test
