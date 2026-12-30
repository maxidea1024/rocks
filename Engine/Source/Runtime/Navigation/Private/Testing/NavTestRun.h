#pragma once

#include "NavTestInputs.h"
#include "NavTestStatus.h"

#include <Base/Types.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Navigation/NavInvokerSettings.h>
#include <Navigation/NavSearchStep.h>
#include <Navigation/Testing/NavTestCostDisplay.h>
#include <Object/ObjectHandle.h>
#include <World/Navigation/NavPath.h>
#include <World/Navigation/NavQueryFilter.h>

namespace rocks {

class DebugTextBatch;
class LineBatcher;
class NavMesh;
class NavigationWorldSubsystem;
class World;

namespace navigation {

// 시험용 Actor 하나의 상태다(Docs/Design/Navigation 10.4절). Actor에는 설정만 있고, 찾은 것은
// 여기에 있다.
struct NavTestRun {
    NavTestRun(Allocator& allocator, ObjectHandle owner) noexcept;

    // Actor의 값을 읽는다. Actor가 없거나 곧 파괴되면 거짓이다. 메모리가 모자라 filter를 옮기지
    // 못하면 readable이 거짓이고 다음 frame에 다시 읽는다.
    bool Read(World& world) noexcept;
    // 바뀐 것이 있으면 다시 찾는다. partner는 없으면 null이다. 자료의 준비는 늘 다시 본다.
    void Update(World& world, NavigationWorldSubsystem& navigation,
                const NavTestRun* partner) noexcept;
    // 결과를 버리고 invoker를 푼다.
    void Stop(NavigationWorldSubsystem& navigation) noexcept;

    void Draw(LineBatcher& out) const noexcept;
    void DrawText(World& world, NavigationWorldSubsystem& navigation,
                  DebugTextBatch& out) const noexcept;

    ObjectHandle actor;
    // Read가 읽은 지금 값이다. 짝, 대상, navmesh는 Update가 채운다.
    NavTestInputs read;
    // otherActor가 가리키는 Actor다.
    ObjectHandle other;
    bool runInGame = false;
    bool hiddenInEditor = false;
    bool readable = false;
    // 결과가 있다.
    bool solved = false;

private:
    void ReadFilter(const NavQueryFilter& source) noexcept;
    void ReadTarget(World& world) noexcept;
    void UpdateInvoker(World& world, NavigationWorldSubsystem& navigation) noexcept;
    void Solve(NavigationWorldSubsystem& navigation) noexcept;
    void SolvePath(NavMesh& navMesh) noexcept;
    void SolveRaycast(NavMesh& navMesh) noexcept;
    void ClearResults() noexcept;

    void DrawActor(LineBatcher& out) const noexcept;
    void DrawTargetQueries(LineBatcher& out) const noexcept;
    void DrawPath(LineBatcher& out) const noexcept;
    void DrawStep(LineBatcher& out) const noexcept;
    void AddStatusText(DebugTextBatch& out) const noexcept;
    void AddStepText(DebugTextBatch& out) const noexcept;

    NavQueryFilter filter_;
    // 마지막에 찾은 뒤로 filter가 바뀌었다.
    bool filterChanged_ = false;
    bool readFailureReported_ = false;
    // 그리기에만 드는 값이다.
    bool showDataReadyInRadius_ = false;
    bool showDataReadyToTarget_ = false;
    double dataReadyRadius_ = 0.0;
    bool showSearchedPolygons_ = true;
    bool showBestPath_ = true;
    bool showChanges_ = false;
    NavTestCostDisplay costDisplay_ = NavTestCostDisplay::Total;
    // Actor가 바라는 invoker다. 바라지 않으면 비어 있다.
    Optional<NavInvokerSettings> wantedInvoker_;
    // 마지막에 등록한(또는 등록하려 한) invoker다.
    Optional<NavInvokerSettings> invoker_;

    // 결과와 그것을 찾은 값이다.
    NavTestInputs inputs_;
    NavTestStatus status_ = NavTestStatus::Idle;
    bool outOfNodes_ = false;
    uint64 pathNanoseconds_ = 0;
    // navmesh에서 띄워 그리는 높이다.
    Vec3d lift_;
    Optional<Vec3d> projected_;
    NavPath path_;
    NavSearchStep step_;
    Optional<Vec3d> wall_;
    // raycast가 막힌 자리다.
    Optional<Vec3d> raycastHit_;
    // raycast가 끝까지 가서 대상 밑의 다각형에 닿았다.
    bool raycastReachedTarget_ = false;
    bool readyInRadius_ = false;
    bool readyToTarget_ = false;
};

} // namespace navigation

} // namespace rocks
