#pragma once

// 컴포넌트가 navigation system에 보내는 바뀜 알림을 적는 시험 대역이다(Docs/Design/Navigation 13.3·
// 15.4절).
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <World/Navigation/NavigationSystem.h>
#include <World/Primitives/PrimitiveComponent.h>

namespace rocks::test::navigation_notice {

// 받은 알림을 적는다. 질의는 쓰지 않는다.
class NavigationNoticeRecorder final : public NavigationSystem {
public:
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

    void OnNavigationElementChanged(PrimitiveComponent& primitive,
                                    NavElementChange change) noexcept override {
        if (change == NavElementChange::DataChanged) {
            ++dataChanges;
            pendingChanges += primitive.IsNavigationGeometryPending() ? 1u : 0u;
        }
    }

    void OnNavigationInstancesChanged(PrimitiveComponent&,
                                      Span<const Transform> transforms) noexcept override {
        ++instanceChanges;
        changed.Clear();
        CHECK(changed.TryAppend(transforms));
    }

    void Clear() noexcept {
        changed.Clear();
        dataChanges = 0;
        pendingChanges = 0;
        instanceChanges = 0;
    }

    // 마지막 알림이 expected 자리들을 이 차례로 실었고 그 밖의 알림이 없었는지다.
    bool GotOnly(Span<const Vec3d> expected) const noexcept {
        if (instanceChanges != 1 || dataChanges != 0 || changed.Size() != expected.Size()) {
            return false;
        }

        for (usize at = 0; at < expected.Size(); ++at) {
            if (!changed[at].translation.Equals(expected[at], 1.0e-6)) {
                return false;
            }
        }

        return true;
    }

    SystemAllocator allocator;
    Array<Transform> changed{allocator};
    uint32 dataChanges = 0;
    // dataChanges 가운데 컴포넌트가 형상을 기다리는 동안 온 것이다.
    uint32 pendingChanges = 0;
    uint32 instanceChanges = 0;
};

} // namespace rocks::test::navigation_notice
