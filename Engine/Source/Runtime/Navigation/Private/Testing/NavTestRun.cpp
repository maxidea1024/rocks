#include "NavTestRun.h"

#include "../NavDebugLift.h"
#include "../NavigationLog.h"

#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Navigation/NavMesh.h>
#include <Navigation/NavWall.h>
#include <Navigation/NavigationAllocator.h>
#include <Navigation/NavigationWorldSubsystem.h>
#include <Navigation/Testing/NavTestActor.generated.h>
#include <Navigation/Testing/NavTestActor.h>
#include <Platform/Clock.h>
#include <World/Actor.generated.h>
#include <World/Navigation/NavLocation.h>
#include <World/Navigation/NavPathQuery.h>
#include <World/Navigation/NavPathResult.h>
#include <World/Navigation/NavRaycastResult.h>
#include <World/World.h>

namespace rocks::navigation {

namespace {

// navmesh에서 띄워 그리는 높이(cm)다(UE NavMeshDrawOffset). agent 반경의 1/10을 더한다.
constexpr double NavTestDrawOffset = 10.0;

bool SameFilterArea(const NavFilterArea& a, const NavFilterArea& b) noexcept {
    return a.area == b.area && a.excluded == b.excluded &&
           a.overrideTravelCost == b.overrideTravelCost &&
           a.travelCostOverride == b.travelCostOverride &&
           a.overrideEnteringCost == b.overrideEnteringCost &&
           a.enteringCostOverride == b.enteringCostOverride;
}

bool SameNavFilter(const NavQueryFilter& a, const NavQueryFilter& b) noexcept {
    if (a.includeFlags != b.includeFlags || a.excludeFlags != b.excludeFlags ||
        a.areas.Size() != b.areas.Size()) {
        return false;
    }

    for (usize i = 0; i < a.areas.Size(); ++i) {
        if (!SameFilterArea(a.areas[i], b.areas[i])) {
            return false;
        }
    }

    return true;
}

bool SameInvoker(const Optional<NavInvokerSettings>& a,
                 const Optional<NavInvokerSettings>& b) noexcept {
    if (!a.HasValue() || !b.HasValue()) {
        return a.HasValue() == b.HasValue();
    }

    return a.Value().generationRadius == b.Value().generationRadius &&
           a.Value().removalRadius == b.Value().removalRadius;
}

NavAgentProperties AgentOf(const NavTestInputs& inputs) noexcept {
    NavAgentProperties agent;
    agent.radius = inputs.agentRadius;
    agent.height = inputs.agentHeight;
    agent.preferredAgent = inputs.agentName;
    return agent;
}

} // namespace

NavTestRun::NavTestRun(Allocator& allocator, ObjectHandle owner) noexcept
    : actor(owner), filter_(allocator), path_(NavigationAllocator()), step_(allocator) {
}

bool NavTestRun::Read(World& world) noexcept {
    // 파괴는 frame 끝에 하므로 그때까지 Actor가 남아 있다.
    if (world.IsPendingDestroy(actor)) {
        return false;
    }

    readable = true;
    const auto opened = world.With<NavTestActor>(actor, [&](NavTestActor& value) noexcept {
        read.location = value.ActorLocation();
        read.agentRadius = value.agent.radius;
        read.agentHeight = value.agent.height;
        read.agentName = value.agent.preferredAgent;
        read.queryExtent = value.queryExtent;
        read.searchStart = value.searchStart;
        read.costLimitFactor = value.costLimitFactor;
        read.minimumCostLimit = value.minimumCostLimit;
        read.requireNavigableEndLocation = value.requireNavigableEndLocation;
        read.cornerOffset = value.cornerOffset;
        read.showDistanceToWall = value.showDistanceToWall;
        read.showRaycastToTarget = value.showRaycastToTarget;
        read.stepToDraw = value.stepToDraw;
        read.target = value.queryTarget.Handle();
        other = value.otherActor.Handle();
        runInGame = value.runInGame;
#if ROCKS_WITH_EDITOR_DATA
        hiddenInEditor = value.IsTemporarilyHiddenInEditor();
#endif
        showDataReadyInRadius_ = value.showDataReadyInRadius;
        showDataReadyToTarget_ = value.showDataReadyToTarget;
        dataReadyRadius_ = static_cast<double>(value.dataReadyRadius);
        showSearchedPolygons_ = value.showSearchedPolygons;
        showBestPath_ = value.showBestPath;
        showChanges_ = value.showChanges;
        costDisplay_ = value.costDisplay;
        wantedInvoker_.Reset();
        if (value.actsAsInvoker) {
            wantedInvoker_ = NavInvokerSettings{.generationRadius = value.invokerGenerationRadius,
                                                .removalRadius = value.invokerRemovalRadius};
        }

        ReadFilter(value.filter);
    });
    if (!opened) {
        return false;
    }

    ReadTarget(world);
    if (!readable && !readFailureReported_) {
        readFailureReported_ = true;
        Log::Warning(LogNavigation,
                     "Navigation test actor {Actor} can't copy its filter: out of memory",
                     world.GetEntityId(actor));
    }

    return true;
}

void NavTestRun::ReadFilter(const NavQueryFilter& source) noexcept {
    if (!SameNavFilter(filter_, source)) {
        filterChanged_ = true;
        readable = filter_.TryCopyFrom(source).IsOk();
    }
}

void NavTestRun::ReadTarget(World& world) noexcept {
    read.targetLocation = Vec3d();
    const auto found = read.target.IsNull() || world.IsPendingDestroy(read.target)
                           ? Result<Vec3d>::Failure(ErrorCode::NotFound)
                           : world.With<Actor>(read.target, [](const Actor& target) noexcept {
                                 return target.ActorLocation();
                             });
    if (found) {
        read.targetLocation = found.Value();
    } else {
        read.target = {};
    }

    // 없어진 Actor를 가리키면 아무도 가리키지 않은 것이다.
    if (!other.IsNull() && (world.IsPendingDestroy(other) ||
                            !world.With<Actor>(other, [](const Actor&) noexcept {}))) {
        other = {};
    }
}

void NavTestRun::Update(World& world, NavigationWorldSubsystem& navigation,
                        const NavTestRun* partner) noexcept {
    UpdateInvoker(world, navigation);
    // 이름과 크기를 모르는 agent를 찾았다는 Warning은 게임의 질의에 남겨 둔다.
    const NavAgentProperties agent = AgentOf(read);
    read.agentIndex = navigation.FindAgent(agent).index;
    read.buildSerial = 0;
    read.version = 0;
    if (read.agentIndex < navigation.AgentCount()) {
        const NavMesh& navMesh = navigation.AgentNavMesh(read.agentIndex);
        read.buildSerial = navMesh.BuildSerial();
        read.version = navMesh.Version();
    }

    read.partner = partner != nullptr ? partner->actor : ObjectHandle{};
    read.partnerLocation = partner != nullptr ? partner->read.location : Vec3d();
    if (!solved || filterChanged_ || !(read == inputs_)) {
        inputs_ = read;
        filterChanged_ = false;
        solved = true;
        Solve(navigation);
    }

    // 기다리는 tile은 navmesh의 판이 그대로여도 줄어든다.
    readyInRadius_ =
        showDataReadyInRadius_ &&
        navigation.IsDataReadyAround(read.location, read.location, dataReadyRadius_, agent);
    readyToTarget_ =
        showDataReadyToTarget_ && !read.target.IsNull() &&
        navigation.IsDataReadyAround(read.location, read.targetLocation, dataReadyRadius_, agent);
}

void NavTestRun::Stop(NavigationWorldSubsystem& navigation) noexcept {
    if (invoker_.HasValue()) {
        invoker_.Reset();
        navigation.UnregisterNavigationInvoker(actor);
    }

    if (solved) {
        solved = false;
        ClearResults();
    }
}

void NavTestRun::UpdateInvoker(World& world, NavigationWorldSubsystem& navigation) noexcept {
    if (SameInvoker(wantedInvoker_, invoker_)) {
        return;
    }

    // 등록하지 못해도 값이 바뀔 때까지 다시 하지 않는다.
    invoker_ = wantedInvoker_;
    if (!wantedInvoker_.HasValue()) {
        navigation.UnregisterNavigationInvoker(actor);
        return;
    }

    if (auto registered = navigation.RegisterNavigationInvoker(actor, wantedInvoker_.Value());
        !registered) {
        // 앞의 반경이 남아 있으면 보이는 값과 다르다.
        navigation.UnregisterNavigationInvoker(actor);
        Log::Warning(LogNavigation,
                     "Navigation test actor {Actor} can't be a navigation invoker: {Error}",
                     world.GetEntityId(actor), ErrorCodeName(registered.Error()));
    }
}

void NavTestRun::ClearResults() noexcept {
    status_ = NavTestStatus::Idle;
    outOfNodes_ = false;
    pathNanoseconds_ = 0;
    projected_.Reset();
    path_ = NavPath(NavigationAllocator());
    step_.Clear();
    wall_.Reset();
    raycastHit_.Reset();
    raycastReachedTarget_ = false;
}

void NavTestRun::Solve(NavigationWorldSubsystem& navigation) noexcept {
    ClearResults();
    if (inputs_.buildSerial == 0) {
        status_ = inputs_.searchStart ? NavTestStatus::NoNavMesh : NavTestStatus::Idle;
        return;
    }

    NavMesh& navMesh = navigation.AgentNavMesh(inputs_.agentIndex);
    lift_ = DebugLift(navMesh, NavTestDrawOffset);
    if (const auto found = navMesh.ProjectPoint(inputs_.location, inputs_.queryExtent, &filter_)) {
        projected_ = found.Value().location;
    }

    if (inputs_.showDistanceToWall) {
        if (const auto wall = navMesh.FindNearestWall(inputs_.location, {}, &filter_)) {
            wall_ = wall.Value().location;
        }
    }

    if (inputs_.showRaycastToTarget && !inputs_.target.IsNull()) {
        SolveRaycast(navMesh);
    }

    if (!inputs_.searchStart) {
        return;
    }

    if (inputs_.partner.IsNull()) {
        status_ = NavTestStatus::NoPartner;
        return;
    }

    SolvePath(navMesh);
}

void NavTestRun::SolveRaycast(NavMesh& navMesh) noexcept {
    const NavRaycastResult cast =
        navMesh.Raycast(inputs_.location, inputs_.targetLocation, &filter_);
    if (cast.result != NavQueryResult::Success || cast.hit) {
        raycastHit_ = cast.result == NavQueryResult::Success ? cast.hitLocation : inputs_.location;
        return;
    }

    // 끝점의 다각형은 끝점에서 끝점으로 쏜 raycast가 선 다각형이다. 높이가 다른 다각형에서 끝났으면
    // 둘이 다르다(UE IsNodeRefValid·bRaycastToQueryTargetEndsInCorridor).
    const NavRaycastResult target =
        navMesh.Raycast(inputs_.targetLocation, inputs_.targetLocation, &filter_);
    raycastReachedTarget_ = target.result == NavQueryResult::Success &&
                            target.hitPoly != InvalidNavPolyRef && target.hitPoly == cast.hitPoly;
}

void NavTestRun::SolvePath(NavMesh& navMesh) noexcept {
    NavPathQuery query;
    query.start = inputs_.location;
    query.end = inputs_.partnerLocation;
    query.filter = &filter_;
    query.queryExtent = inputs_.queryExtent;
    query.requireNavigableEndLocation = inputs_.requireNavigableEndLocation;
    if (inputs_.costLimitFactor > 0.0f) {
        if (const Result<double> scale = navMesh.HeuristicScale(&filter_)) {
            query.costLimit = math::Max(static_cast<double>(inputs_.costLimitFactor) *
                                            scale.Value() * (query.end - query.start).Length(),
                                        static_cast<double>(inputs_.minimumCostLimit));
        }
    }

    const uint64 started = platform::MonotonicNanoseconds();
    NavPathResult found = navMesh.FindPath(query);
    pathNanoseconds_ = platform::MonotonicNanoseconds() - started;
    outOfNodes_ = found.outOfNodes;
    if (found.result == NavQueryResult::Success) {
        status_ = found.partial ? NavTestStatus::PartialPath : NavTestStatus::Path;
        path_ = Move(found.path);
        if (inputs_.cornerOffset > 0.0f) {
            if (Result<void> offset =
                    navMesh.OffsetPathFromCorners(path_, static_cast<double>(inputs_.cornerOffset));
                !offset) {
                Log::Warning(LogNavigation,
                             "Navigation test can't move its path away from corners: {Error}",
                             ErrorCodeName(offset.Error()));
            }
        }
    } else {
        status_ = found.startNotNavigable ? NavTestStatus::NoStart : NavTestStatus::NoPath;
    }

    // 단계의 수는 늘 센다(10.4절의 글자).
    if (auto inspected = navMesh.InspectSearch(query, inputs_.stepToDraw, step_);
        !inspected && inspected.Error() != ErrorCode::InvalidArgument) {
        Log::Warning(LogNavigation, "Navigation test can't show its search steps: {Error}",
                     ErrorCodeName(inspected.Error()));
    }
}

} // namespace rocks::navigation
