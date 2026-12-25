#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Ai/AiMessage.h>
#include <Gameplay/Ai/PathFollowingComponent.generated.h>
#include <Gameplay/Ai/PathFollowingComponent.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/Controller.h>
#include <Gameplay/GameplayTypes.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/ComponentValueChecks.h>
#include <World/Movement/MovementComponent.generated.h>
#include <World/Movement/NavMovementComponent.generated.h>
#include <World/Movement/NavMovementComponent.h>
#include <World/Movement/PathFollowingAgentComponent.generated.h>
#include <Object/Interface.h>
#include <World/Navigation/INavLinkCustom.generated.h>
#include <World/Navigation/INavLinkCustom.h>
#include <World/Navigation/NavigationSystem.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

// 경로 추종 컴포넌트다(UE UPathFollowingComponent — Docs/Design/EngineRuntime 39.4절). CR39b는
// 이동 연결·요청 id·끝내기·상태·move focus, CR39c는 요청·구간·도착 판정·감속·막힘·멈춤 재개·목표
// 충돌, CR39d는 경로 관찰(내비 바뀜·목표 이동 다시 찾기·link 위 미룸)을 맡는다.
namespace rocks {

namespace {

// pawn의 컴포넌트 순서로 처음 NavMovementComponent다(UE FindComponentByInterface<
// INavMovementInterface>).
ObjectHandle FirstNavMovementOf(World& world, ObjectHandle pawn) noexcept {
    auto components = world.With<Actor>(pawn, [&](Actor& actor) noexcept {
        for (const ObjectHandle component : actor.Components()) {
            if (world.With<NavMovementComponent>(component,
                                                 [](NavMovementComponent&) noexcept {})) {
                return component;
            }
        }

        return ObjectHandle{};
    });
    return components ? components.Value() : ObjectHandle{};
}

// 수평 거리 제곱이다(UE SizeSquared2D).
double PathFollowingDistance2DSquared(const Vec3d& a, const Vec3d& b) noexcept {
    const double x = b.x - a.x;
    const double y = b.y - a.y;
    return x * x + y * y;
}

bool PathFollowingFiniteNonNegative(double value) noexcept {
    return math::IsFinite(value) && value >= 0.0;
}

// actor root의 월드 회전이다(root가 없으면 단위 — UE GetActorQuat).
Quatd PathFollowingActorQuat(World& world, ObjectHandle actor) noexcept {
    auto root =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
    if (!root || root.Value().IsNull()) {
        return Quatd::Identity();
    }

    auto rotation = world.With<SceneComponent>(
        root.Value(), [](SceneComponent& scene) noexcept { return scene.WorldQuaternion(); });
    return rotation ? rotation.Value() : Quatd::Identity();
}

// handle의 INavLinkCustom으로 function을 부른다. 살아 있는 smart link가 아니면 거짓이다.
template <class Function>
bool WithPathCustomLink(World& world, ObjectHandle link, Function&& function) noexcept {
    if (link.IsNull()) {
        return false;
    }

    auto borrow = world.Resolve<Object>(link);
    if (!borrow) {
        return false;
    }

    auto cast = ObjectCast<INavLinkCustom>(borrow.Value());
    if (!cast || cast.Value() == nullptr) {
        return false;
    }

    function(*cast.Value());
    return true;
}

// id의 smart link 객체다(navigation이 없거나 모르면 null — UE GetCustomLink).
ObjectHandle PathCustomLinkOf(World& world, NavLinkId id) noexcept {
    NavigationSystem* navSystem = world.GetNavigationSystem();
    return navSystem != nullptr && id.IsValid() ? navSystem->CustomLink(id) : ObjectHandle();
}

} // namespace

PathFollowingComponent::PathFollowingComponent(Allocator& allocator) noexcept
    : PathFollowingAgentComponent(allocator), requestFinished(allocator), path_(allocator),
      filter_(allocator), pendingPath_(allocator), locationSamples_(allocator),
      lockAllocator_(&allocator) {
    // UE bTickComponentOnlyWhenMoving: Tick은 등록하되 Moving일 때만 켠다(SetStatus).
    PrimaryTick().tick = true;
    (void)SetTickEnabled(false);
}

PathFollowingComponent::~PathFollowingComponent() noexcept = default;

Result<void> PathFollowingComponent::OnRegister() noexcept {
    (void)SetTickEnabled(status_ == PathFollowingStatus::Moving);
    return PathFollowingAgentComponent::OnRegister();
}

void PathFollowingComponent::OnUnregister() noexcept {
    UnsubscribeActorHit();
    UnwatchCurrentPath();
    PathFollowingAgentComponent::OnUnregister();
}

void PathFollowingComponent::OnTick(const TickContext& context) noexcept {
    // UE TickComponent(PFC:675). 관찰 질의 갱신·목표 이동 관찰은 UE navigation data Tick 몫이다
    // (39.5절).
    if (status_ == PathFollowingStatus::Moving) {
        UpdateWatchedPathEnds();
        ObserveGoalActor(context.deltaSeconds);
    }

    if (status_ == PathFollowingStatus::Moving) {
        UpdatePathSegment();
    }

    if (status_ == PathFollowingStatus::Moving) {
        FollowPathSegment(context.deltaSeconds);
    }
}

// --- 이동 연결 ---

void PathFollowingComponent::Initialize() noexcept {
    // UE Initialize(PFC:642) — UpdateCachedComponents.
    (void)UpdateMovementComponent(true);
}

void PathFollowingComponent::Cleanup() noexcept {
    // UE Cleanup(PFC:648). 옛 Pawn hit 구독도 푼다(UE는 남긴다 — 풀린 Pawn이 이 컴포넌트에 목표
    // 충돌을 알리지 않게).
    UnsubscribeActorHit();
    SetNavMovement({});
    Reset();
}

void PathFollowingComponent::OnNewPawn(ObjectHandle pawn) noexcept {
    // UE OnNewPawn(PFC:659) — 새 Pawn을 다시 찾는다(인자는 쓰지 않는다).
    (void)pawn;
    (void)UpdateMovementComponent(true);
}

bool PathFollowingComponent::UpdateMovementComponent(bool force) noexcept {
    // UE UpdateMovementComponent(PFC:1496): Pawn이 없으면 연결을 그대로 둔다.
    if ((navMovement_.IsNull() || force) && HasWorld()) {
        World& world = GetWorld();
        const ObjectHandle owner = GetOwner();
        ObjectHandle pawn;
        if (world.With<Pawn>(owner, [](Pawn&) noexcept {})) {
            pawn = owner;
        } else {
            auto controlled = world.With<Controller>(
                owner, [](Controller& controller) noexcept { return controller.PawnHandle(); });
            if (controlled) {
                pawn = controlled.Value();
            }
        }

        if (!pawn.IsNull()) {
            if (pawn != hitPawn_) {
                UnsubscribeActorHit();
                SubscribeActorHit(pawn);
            }

            SetNavMovement(FirstNavMovementOf(world, pawn));
        }
    }

    return !navMovement_.IsNull();
}

void PathFollowingComponent::SubscribeActorHit(ObjectHandle pawn) noexcept {
    // Pawn의 actorHit에 부딪힘 처리기를 건다(UE OnActorBump 등록).
    World& world = GetWorld();
    World* const worldPointer = &world;
    const ObjectHandle self = Handle();
    auto subscribed = world.With<Actor>(pawn, [&](Actor& actor) noexcept {
        return actor.actorHit.TryAddLambda([worldPointer, self](WeakObjectRef<Actor>,
                                                                WeakObjectRef<Actor> other, Vec3d,
                                                                const HitResult&) noexcept {
            (void)worldPointer->With<PathFollowingComponent>(
                self, [&](PathFollowingComponent& component) noexcept {
                    component.OnActorBump(other.Handle());
                });
        });
    });
    if (subscribed) {
        hitPawn_ = pawn;
        hitSubscription_ = subscribed.Value();
    } else {
        Log::Warning(LogGameplay,
                     "Path following could not subscribe to pawn hits; goal actor collisions "
                     "will not finish moves");
    }
}

void PathFollowingComponent::UnsubscribeActorHit() noexcept {
    if (!hitPawn_.IsNull() && HasWorld()) {
        const DelegateHandle subscription = hitSubscription_;
        auto removed = GetWorld().With<Actor>(hitPawn_, [subscription](Actor& actor) noexcept {
            (void)actor.actorHit.Remove(subscription);
        });
        (void)removed;
    }

    hitPawn_ = {};
    hitSubscription_ = {};
}

void PathFollowingComponent::OnActorBump(ObjectHandle other) noexcept {
    // UE OnActorBump(PFC:1521).
    if (hasPath_ && !destinationActor_.IsNull() && destinationActor_ == other && HasWorld() &&
        !GetWorld().IsPendingDestroy(destinationActor_)) {
        collidedWithGoal_ = true;
    }
}

void PathFollowingComponent::SetNavMovement(ObjectHandle movement) noexcept {
    // UE SetNavMovementInterface(PFC:692–726). 옛 연결은 바꿀 때마다 푼다(UE는 null로 바꿀 때만
    // 푼다 — 옛 이동이 파괴된 경로 추종을 가리키지 않게).
    if (!HasWorld()) {
        navMovement_ = {};
        return;
    }

    World& world = GetWorld();
    const ObjectHandle self = Handle();
    if (!navMovement_.IsNull() && navMovement_ != movement) {
        auto released = world.With<NavMovementComponent>(
            navMovement_, [self](NavMovementComponent& value) noexcept {
                if (value.PathFollowingAgent() == self) {
                    value.SetPathFollowingAgent({});
                }
            });
        (void)released;
    }

    navMovement_ = {};
    if (movement.IsNull()) {
        return;
    }

    ObjectHandle previous;
    auto bound =
        world.With<NavMovementComponent>(movement, [&](NavMovementComponent& value) noexcept {
            defaultAcceptanceRadius_ =
                static_cast<double>(value.NavAgentPropertiesForPaths().radius) *
                DefaultAcceptanceRadiusRatio;
            previous = value.PathFollowingAgent();
            value.SetPathFollowingAgent(self);
        });
    // 다른 살아 있는 경로 추종이 이 이동을 쓰고 있었으면 알리고 그 연결을 끊는다(EngineRuntime
    // 42.5.2절 — 두 경로 추종이 정지·착지·link 통지를 나눠 갖지 않게).
    if (bound && !previous.IsNull() && previous != self && !world.IsPendingDestroy(previous)) {
        auto taken = world.With<PathFollowingComponent>(
            previous, [movement](PathFollowingComponent& other) noexcept {
                if (other.navMovement_ != movement) {
                    return false;
                }

                other.navMovement_ = {};
                return true;
            });
        // 경로 추종 컴포넌트가 아닌 agent(PathFollowingAgentComponent 파생)는 끊을 연결이 없어
        // 알리기만 한다. 이미 다른 이동으로 옮긴 경로 추종은 넘겨받기가 아니다. 이전 쪽을 빌리지
        // 못한 경우(이미 빌려 있음)도 연결을 끊지 못한 채 Warning이 난다(드묾).
        if (!taken || taken.Value()) {
            Log::Warning(LogGameplay,
                         "PathFollowingComponent #{Slot} takes over nav movement #{Movement} from "
                         "path following #{Previous}",
                         self.slot, movement.slot, previous.slot);
        }
    }

    if (bound) {
        navMovement_ = movement;
    }
}

// --- 요청 ---

AiRequestId PathFollowingComponent::RequestMove(const AiMoveRequest& request, NavPath&& path,
                                                const NavPathQuery* repath) noexcept {
    // UE RequestMove(PFC:351). 같은 경로 재요청 재개 분기는 없다(ERD124).
    if (resourceLock_.IsLocked()) {
        // UE PFC:356: 잠겨 있으면 거절한다(잠긴 채 움직이지 않는다).
        Log::Info(LogGameplay, "Path following move request rejected: movement is locked");
        return AiRequestId::Invalid();
    }

    const double radius = request.acceptanceRadius == AiMoveRequest::DefaultAcceptanceRadius
                              ? defaultAcceptanceRadius_
                              : request.acceptanceRadius;
    if (path.points.Size() < 2) {
        Log::Warning(LogGameplay,
                     "Path following move request rejected: the path has {Count} points",
                     path.points.Size());
        return AiRequestId::Invalid();
    }

    if (!PathFollowingFiniteNonNegative(radius)) {
        Log::Warning(LogGameplay,
                     "Path following move request rejected: acceptance radius {Radius} is not "
                     "finite and non-negative",
                     radius);
        return AiRequestId::Invalid();
    }

    if (!UpdateMovementComponent(false)) {
        Log::Warning(LogGameplay, "Path following move request has no movement component");
        return AiRequestId::Invalid();
    }

    if (status_ != PathFollowingStatus::Idle) {
        // 끝내기가 속도를 0으로 하지 않게 한다(새 요청이 이어 움직인다).
        stopMovementOnFinish_ = false;
        OnPathFinished(PathFollowingResult::FromCode(PathFollowingResultCode::Aborted,
                                                     PathFollowingResultFlags::NewRequest));
    }

    stopMovementOnFinish_ = true;
    Reset();
    const AiRequestId moveId = StoreRequestId();
    path_ = Move(path);
    hasPath_ = true;
    ++pathUpdateSerial_;
    World& world = GetWorld();
    originalGoalLocation_ = request.goalLocation;
    if (request.IsMoveToActorRequest() && !world.IsPendingDestroy(request.goalActor)) {
        auto location = world.With<Actor>(
            request.goalActor, [](Actor& actor) noexcept { return actor.ActorLocation(); });
        if (location) {
            originalGoalLocation_ = location.Value();
        }
    }

    hasFilter_ = false;
    const NavQueryFilter* filter =
        repath != nullptr && repath->filter != nullptr ? repath->filter : request.filter;
    if (filter != nullptr) {
        if (filter_.TryCopyFrom(*filter)) {
            hasFilter_ = true;
        } else {
            Log::Warning(LogGameplay, "Path following could not copy the move filter; goal clamps "
                                      "use the default filter");
        }
    }

    if (repath != nullptr) {
        repathQuery_ = *repath;
        repathQuery_.filter = hasFilter_ ? &filter_ : nullptr;
        hasRepathQuery_ = true;
    }

    pathSerialWhenPaused_ = 0;
    OnPathUpdated();
    // OnPathUpdated가 요청을 바꿨으면 이 요청은 시작하지 않는다.
    if (currentRequestId_ == moveId) {
        acceptanceRadius_ = radius;
        reachTestIncludesAgentRadius_ = request.reachTestIncludesAgentRadius;
        reachTestIncludesGoalRadius_ = request.reachTestIncludesGoalRadius;
        SetDestinationActor(request.goalActor);
        SetAcceptanceRadius(radius);
        UpdateDecelerationData();
        SetStatus(PathFollowingStatus::Moving);
        SetMoveSegment(DetermineStartingPathPoint(&path_));
        // 시작 점 smart link의 처리기가 이 안에서 새 요청·중단을 했으면 옛 요청 뒤처리를 하지
        // 않는다(AiRuntime 10.6절).
        if (currentRequestId_ != moveId) {
            return moveId;
        }

        WatchCurrentPath();
        // 목표 이동 관찰(UE SetGoalActorObservation — 다시 찾기 질의가 있는 요청만).
        if (hasRepathQuery_ && !destinationActor_.IsNull()) {
            const Optional<Vec3d> observed = GoalObservedLocation();
            observingGoal_ = observed.HasValue();
            goalLocationAtPath_ = observed.HasValue() ? observed.Value() : Vec3d();
        }
    }

    return moveId;
}

void PathFollowingComponent::SetAcceptanceRadius(double radius) noexcept {
    // UE SetAcceptanceRadius(PFC:341).
    acceptanceRadius_ = radius;
    if (hasPath_ && path_.points.Size() > 1 && originalGoalLocation_.HasValue()) {
        preciseCheckStartIndex_ = FindPreciseAcceptanceCheckStartIndex();
    }
}

void PathFollowingComponent::AbortMove(ObjectHandle instigator, uint16 flags, AiRequestId id,
                                       PathFollowingVelocityMode velocityMode) noexcept {
    // UE AbortMove(PFC:469).
    (void)instigator;
    if (status_ == PathFollowingStatus::Idle || !id.IsEquivalent(currentRequestId_)) {
        return;
    }

    stopMovementOnFinish_ = velocityMode == PathFollowingVelocityMode::Reset;
    OnPathFinished(PathFollowingResult::FromCode(
        PathFollowingResultCode::Aborted,
        static_cast<uint16>(flags & PathFollowingResultFlags::UserAbortFlagMask)));
}

AiRequestId PathFollowingComponent::RequestMoveWithImmediateFinish(
    PathFollowingResultCode code, PathFollowingVelocityMode velocityMode) noexcept {
    // UE RequestMoveWithImmediateFinish(PFC:480).
    stopMovementOnFinish_ = velocityMode == PathFollowingVelocityMode::Reset;
    if (status_ != PathFollowingStatus::Idle) {
        OnPathFinished(PathFollowingResult::FromCode(PathFollowingResultCode::Aborted,
                                                     PathFollowingResultFlags::NewRequest));
    }

    const AiRequestId id = StoreRequestId();
    OnPathFinished(PathFollowingResult::FromCode(code, PathFollowingResultFlags::None));
    return id;
}

void PathFollowingComponent::PauseMove(AiRequestId id,
                                       PathFollowingVelocityMode velocityMode) noexcept {
    // UE PauseMove(PFC:495). Idle은 멈추지 않는다(요청 없는 Paused를 막는다 — 39.4절).
    if (status_ != PathFollowingStatus::Moving || !id.IsEquivalent(currentRequestId_)) {
        return;
    }

    if (velocityMode == PathFollowingVelocityMode::Reset && HasMovementAuthority() && HasWorld()) {
        auto stopped = GetWorld().With<NavMovementComponent>(
            navMovement_,
            [](NavMovementComponent& movement) noexcept { movement.StopMovementKeepPathing(); });
        (void)stopped;
    }

    const Optional<Vec3d> feet = AgentFeetLocation();
    locationWhenPaused_ = feet.HasValue() ? feet.Value() : Vec3d();
    pathSerialWhenPaused_ = hasPath_ ? pathUpdateSerial_ : 0;
    SetStatus(PathFollowingStatus::Paused);
    UpdateMoveFocus();
}

void PathFollowingComponent::ResumeMove(AiRequestId id) noexcept {
    // UE ResumeMove(PFC:518). Idle은 잇지 않는다(끝 알림을 내지 않게 — 39.4절).
    if (status_ == PathFollowingStatus::Idle || !id.IsValid() ||
        !id.IsEquivalent(currentRequestId_)) {
        return;
    }

    const bool movedDuringPause = ShouldCheckPathOnResume();
    if (IsOnPath()) {
        SetStatus(PathFollowingStatus::Moving);
        const bool pathUpdated = hasPath_ && pathUpdateSerial_ > pathSerialWhenPaused_;
        if (movedDuringPause || pathUpdated) {
            SetMoveSegment(DetermineStartingPathPoint(&path_));
        } else {
            UpdateMoveFocus();
        }
    } else {
        OnPathFinished(PathFollowingResult::FromCode(PathFollowingResultCode::OffPath,
                                                     PathFollowingResultFlags::None));
    }
}

bool PathFollowingComponent::ShouldCheckPathOnResume() const noexcept {
    // UE ShouldCheckPathOnResume(PFC:558).
    const Optional<Vec3d> feet = AgentFeetLocation();
    if (navMovement_.IsNull() || !feet.HasValue()) {
        return true;
    }

    double radius = 0.0;
    double halfHeight = 0.0;
    AgentCylinder(radius, halfHeight);
    const double moved2DSquared = PathFollowingDistance2DSquared(locationWhenPaused_, feet.Value());
    const double movedZ = math::Abs(feet.Value().z - locationWhenPaused_.z);
    return !(moved2DSquared < radius * radius && movedZ < halfHeight * ResumeHeightRatio);
}

void PathFollowingComponent::LockResource(AiRequestPriority priority) noexcept {
    // UE LockResource(PFC:1936). UE 로그는 이름 enum에 Status를 넘긴다(잘못) — 잠긴 우선순위를
    // 쓴다.
    const bool wasLocked = resourceLock_.IsLocked();
    resourceLock_.SetLock(priority);
    if (wasLocked) {
        return;
    }

    String names(*lockAllocator_);
    if (auto described = resourceLock_.DescribeLockPriorities(names); !described) {
        Log::Error(LogGameplay, "Path following can't describe its resource lock: {Error}",
                   ErrorCodeName(described.Error()));
    } else {
        Log::Info(LogGameplay, "Locking Move by source {Names}", names.View());
    }

    PauseMove();
}

void PathFollowingComponent::ClearResourceLock(AiRequestPriority priority) noexcept {
    // UE ClearResourceLock(PFC:1949).
    const bool wasLocked = resourceLock_.IsLocked();
    resourceLock_.ClearLock(priority);
    if (wasLocked && !resourceLock_.IsLocked()) {
        Log::Info(LogGameplay, "Unlocking Move");
        ResumeMove();
    }
}

void PathFollowingComponent::ForceUnlockResource() noexcept {
    // UE ForceUnlockResource(PFC:1961).
    const bool wasLocked = resourceLock_.IsLocked();
    resourceLock_.ForceClearAllLocks();
    if (wasLocked) {
        Log::Info(LogGameplay, "Unlocking Move - forced");
        ResumeMove();
    }
}

bool PathFollowingComponent::IsOnPath() const noexcept {
    // UE IsOnPath(PFC:1536): 통로가 빈 직선 경로는 늘 경로 위다.
    if (!HasValidPath()) {
        return false;
    }

    if (path_.corridor.IsEmpty()) {
        return true;
    }

    const NavLocation location = CurrentNavLocation();
    return location.polyRef != InvalidNavPolyRef && path_.corridor.Contains(location.polyRef);
}

NavLocation PathFollowingComponent::CurrentNavLocation() const noexcept {
    // UE GetCurrentNavLocation(PFC:1719) — 이동 소유 Pawn의 nav agent 위치(UE GetNavLocation).
    if (navMovement_.IsNull() || !HasWorld()) {
        return {};
    }

    World& world = GetWorld();
    NavigationSystem* const navigation = world.GetNavigationSystem();
    if (navigation == nullptr) {
        return {};
    }

    const Optional<Vec3d> agentLocation = AgentNavLocation();
    if (!agentLocation.HasValue()) {
        return {};
    }

    if (!hasNavLocation_ ||
        !agentLocation.Value().Equals(currentNavLocation_.location, NavLocationTolerance)) {
        double radius = 0.0;
        double halfHeight = 0.0;
        AgentCylinder(radius, halfHeight);
        auto projected = navigation->ProjectPoint(
            agentLocation.Value(), Vec3d(radius, radius, halfHeight), AgentProperties());
        // 실패해도 위치는 기억한다(UE는 실패한 투영의 다각형을 비우고 위치는 남긴다 — 같은 자리에서
        // 다시 투영하지 않는다).
        currentNavLocation_ = projected ? projected.Value() : NavLocation{agentLocation.Value()};
        hasNavLocation_ = true;
    }

    return currentNavLocation_;
}

// --- 끝내기 ---

AiRequestId PathFollowingComponent::StoreRequestId() noexcept {
    // 0(Current)과 최댓값(Invalid)은 건너뛴다.
    currentRequestId_ = AiRequestId::FromValue(nextRequestId_);
    ++nextRequestId_;
    if (nextRequestId_ == AiRequestId::InvalidValue) {
        nextRequestId_ = AiRequestId::CurrentValue + 1;
    }

    return currentRequestId_;
}

void PathFollowingComponent::OnPathFinished(const PathFollowingResult& result) noexcept {
    // UE OnPathFinished(PFC:578): 쓰던 smart link를 먼저 끝낸다.
    if (!currentCustomLink_.IsNull() && HasWorld()) {
        const ObjectHandle self = Handle();
        (void)WithPathCustomLink(
            GetWorld(), currentCustomLink_,
            [self](INavLinkCustom& link) noexcept { link.OnLinkMoveFinished(self); });
        currentCustomLink_ = {};
    }

    lastMoveReachedGoal_ = result.IsSuccess() && !HasPartialPath();
    const AiRequestId finished = currentRequestId_;
    Reset();
    UpdateMoveFocus();
    if (ShouldStopMovementOnPathFinished()) {
        auto stopped = GetWorld().With<NavMovementComponent>(
            navMovement_,
            [](NavMovementComponent& movement) noexcept { movement.StopMovementKeepPathing(); });
        (void)stopped;
    }

    // 상태를 비운 뒤 알린다(받는 쪽이 새 요청을 해도 된다).
    if (HasWorld()) {
        World& world = GetWorld();
        requestFinished.Broadcast({world.Objects(), world.Access(), Handle()}, finished, result);
        SendMoveFinishedMessage(world, finished, result);
    }
}

void PathFollowingComponent::SendMoveFinishedMessage(World& world, AiRequestId finished,
                                                     const PathFollowingResult& result) noexcept {
    // UE OnPathFinished: 주인 Controller의 brain에 MoveFinished 메시지(flag는 결과 flag 하위 8
    // bit)를 보낸다(Docs/Design/AiRuntime 4.10절). 주인이 Controller가 아니면 보내지 않는다(UE
    // Cast<AController>).
    const ObjectHandle owner = GetOwner();
    if (owner.IsNull() || !world.Resolve<Controller>(owner)) {
        return;
    }

    NamePool* names = world.Objects().Names();
    auto name = names ? names->TryIntern(AiMessageNames::MoveFinished)
                      : Result<Name>::Failure(ErrorCode::NotReady);
    if (!name) {
        Log::Warning(LogGameplay, "Path following can't name the move finished message: {Error}",
                     ErrorCodeName(name.Error()));
        return;
    }

    AiMessage message(name.Value(), Handle(), finished,
                      result.IsSuccess() ? AiMessageStatus::Success : AiMessageStatus::Failure);
    message.SetFlags(static_cast<uint8>(result.flags & NumericLimits<uint8>::Max()));
    SendAiMessage(world, owner, message);
}

bool PathFollowingComponent::ShouldStopMovementOnPathFinished() const noexcept {
    // UE ShouldStopMovementOnPathFinished(PFC:623).
    if (!stopMovementOnFinish_ || navMovement_.IsNull() || !HasMovementAuthority() || !HasWorld()) {
        return false;
    }

    auto acceleration = GetWorld().With<NavMovementComponent>(
        navMovement_, [](NavMovementComponent& movement) noexcept {
            return movement.UseAccelerationForPathFollowing();
        });
    return acceleration && !acceleration.Value();
}

// --- 상태 ---

void PathFollowingComponent::SetStatus(PathFollowingStatus status) noexcept {
    // UE SetStatus(PFC:172) — bTickComponentOnlyWhenMoving.
    status_ = status;
    (void)SetTickEnabled(status == PathFollowingStatus::Moving);
}

void PathFollowingComponent::Reset() noexcept {
    // UE Reset(PFC:801). 경로 관찰도 끝낸다(39.5절).
    UnwatchCurrentPath();
    hasRepathQuery_ = false;
    pathInvalid_ = false;
    hasPendingPath_ = false;
    pendingPath_.points.Clear();
    pendingPath_.corridor.Clear();
    observingGoal_ = false;
    goalObservationElapsed_ = 0.0;
    moveSegmentStartIndex_ = 0;
    moveSegmentStartRef_ = InvalidNavPolyRef;
    moveSegmentEndRef_ = InvalidNavPolyRef;
    moveSegmentCustomLink_ = {};
    moveSegmentUsesCustomReach_ = false;
    decelerationSegmentIndex_ = NoPathIndex;
    ResetBlockDetectionData();
    path_.points.Clear();
    path_.corridor.Clear();
    path_.partial = false;
    hasPath_ = false;
    destinationActor_ = {};
    moveOffset_ = Vec3d();
    currentDestination_ = {};
    moveSegmentDirection_ = Vec3d();
    acceptanceRadius_ = defaultAcceptanceRadius_;
    reachTestIncludesAgentRadius_ = true;
    reachTestIncludesGoalRadius_ = true;
    collidedWithGoal_ = false;
    walkingNavLinkStart_ = false;
    preciseCheckStartIndex_ = NoPathIndex;
    originalGoalLocation_ = {};
    currentRequestId_ = AiRequestId::Invalid();
    SetStatus(PathFollowingStatus::Idle);
}

Optional<Vec3d> PathFollowingComponent::MoveFocus(bool allowStrafe) const noexcept {
    // UE GetMoveFocus(PFC:757).
    if (allowStrafe && !destinationActor_.IsNull() && HasWorld()) {
        World& world = GetWorld();
        if (!world.IsPendingDestroy(destinationActor_)) {
            auto location = world.With<Actor>(
                destinationActor_, [](Actor& actor) noexcept { return actor.ActorLocation(); });
            if (location) {
                return location.Value();
            }
        }
    }

    if (!currentDestination_.HasValue()) {
        return {};
    }

    return currentDestination_.Value() + moveSegmentDirection_ * MoveFocusDistance;
}

void PathFollowingComponent::UpdateMoveFocus() noexcept {
    // UE UpdateMoveFocus(PFC:1683).
    if (!HasWorld()) {
        return;
    }

    const PathFollowingStatus status = status_;
    auto updated = GetWorld().With<AiController>(GetOwner(), [&](AiController& ai) noexcept {
        if (status == PathFollowingStatus::Moving) {
            const Optional<Vec3d> focus = MoveFocus(ai.AllowsStrafe());
            if (focus.HasValue()) {
                (void)ai.SetFocalPoint(focus.Value(), AiFocusPriority::Move);
            }
        } else if (status == PathFollowingStatus::Idle) {
            ai.ClearFocus(AiFocusPriority::Move);
        }
    });
    (void)updated;
}

// --- 구간 ---

int64 PathFollowingComponent::DetermineStartingPathPoint(const NavPath* considered) const noexcept {
    // UE DetermineStartingPathPoint(PFC:836). 기반은 지금 경로로 고른다(considered가 null이어도
    // — 새 경로 없이 다시 고르기).
    (void)considered;
    if (!HasValidPath()) {
        return NoPathIndex;
    }

    const int64 count = static_cast<int64>(path_.points.Size());
    // 이전 구간의 두 다각형이 새 경로에서 이어진 두 점이면 그 구간이다(직선 경로는 보지 않는다).
    if (moveSegmentStartRef_ != InvalidNavPolyRef && moveSegmentEndRef_ != InvalidNavPolyRef &&
        !path_.corridor.IsEmpty()) {
        for (int64 index = 0; index + 1 < count; ++index) {
            if (path_.points[static_cast<usize>(index)].polyRef == moveSegmentStartRef_ &&
                path_.points[static_cast<usize>(index + 1)].polyRef == moveSegmentEndRef_) {
                return index;
            }
        }
    }

    if (navMovement_.IsNull()) {
        return NoPathIndex;
    }

    if (count <= 2) {
        return 0;
    }

    // 점 0·1 중 수평으로 가까운 쪽(거의 같으면 높이 차가 작은 쪽)이다.
    const Optional<Vec3d> feet = AgentFeetLocation();
    const Vec3d current = feet.HasValue() ? feet.Value() : Vec3d();
    const Vec3d& first = path_.points[0].location;
    const Vec3d& second = path_.points[1].location;
    const double toFirst = PathFollowingDistance2DSquared(current, first);
    const double toSecond = PathFollowingDistance2DSquared(current, second);
    if (math::IsNearlyEqual(toFirst, toSecond, math::SmallNumber<double>)) {
        return math::Abs(current.z - first.z) < math::Abs(current.z - second.z) ? 0 : 1;
    }

    return toFirst < toSecond ? 0 : 1;
}

void PathFollowingComponent::SetMoveSegment(int64 start) noexcept {
    // UE SetMoveSegment(PFC:897).
    if (!hasPath_) {
        return;
    }

    const int64 count = static_cast<int64>(path_.points.Size());
    if (start < 0 || start + 1 >= count) {
        return;
    }

    int64 end = DetermineCurrentTargetPathPoint(start);
    if (end <= start || end >= count) {
        return;
    }

    moveSegmentStartIndex_ = start;
    moveSegmentEndIndex_ = end;
    const NavPathPoint& startPoint = path_.points[static_cast<usize>(start)];
    // 같은 점 건너뛰기 앞의 다음 점이다(UE PathPt1 — PFC:911).
    const NavLinkId nextLinkId = path_.points[static_cast<usize>(end)].customLinkId;
    moveSegmentStartRef_ = startPoint.polyRef;
    moveSegmentEndRef_ = path_.points[static_cast<usize>(end)].polyRef;
    const Vec3d segmentStart = startPoint.location;
    Vec3d segmentEnd = path_.points[static_cast<usize>(end)].location;
    // 방향이 0이 되지 않게 같은 점이면 다음 점으로 넘긴다.
    if (segmentStart.Equals(segmentEnd, SamePointTolerance) && end + 1 < count) {
        ++end;
        moveSegmentEndIndex_ = end;
        segmentEnd = path_.points[static_cast<usize>(end)].location;
    }

    currentDestination_ = segmentEnd;
    // 다음 구간이 사용자 도착 조건 smart link인지 캐시한다(UE PFC:930–947).
    World& world = GetWorld();
    moveSegmentCustomLink_ = {};
    moveSegmentUsesCustomReach_ = false;
    if (nextLinkId.IsValid()) {
        const ObjectHandle nextLink = PathCustomLinkOf(world, nextLinkId);
        const ObjectHandle self = Handle();
        bool usesCustomReach = false;
        if (WithPathCustomLink(world, nextLink, [&](INavLinkCustom& link) noexcept {
                usesCustomReach = link.IsLinkUsingCustomReachCondition(self);
            })) {
            moveSegmentCustomLink_ = nextLink;
            moveSegmentUsesCustomReach_ = usesCustomReach;
        }
    }

    const NavPathPoint& endPoint = path_.points[static_cast<usize>(end)];
    if (end + 1 == count) {
        currentAcceptanceRadius_ = FinalAcceptanceRadius();
    } else if ((endPoint.flags & NavPathPointOffMeshLink) != 0) {
        currentAcceptanceRadius_ = navLinkAcceptanceRadius_;
    } else {
        currentAcceptanceRadius_ = pathPointAcceptanceRadius_;
    }

    moveSegmentDirection_ = component_checks::SafeNormal(segmentEnd - segmentStart);
    walkingNavLinkStart_ = (startPoint.flags & NavPathPointOffMeshLink) != 0;
    // smart link를 지나기 시작한다(UE PFC:959–963 — 찾지 못한 null도 넘겨 이전 link를 끝낸다).
    if (startPoint.customLinkId.IsValid()) {
        StartUsingCustomLink(PathCustomLinkOf(world, startPoint.customLinkId), segmentEnd);
    }

    UpdateMoveFocus();
    UpdateDecelerationData();
}

ObjectHandle PathFollowingComponent::MovingActor() const noexcept {
    // UE NotifySmartLinkReached: 주인이 Controller면 그 Pawn.
    const ObjectHandle owner = GetOwner();
    if (!HasWorld()) {
        return owner;
    }

    auto controlled = GetWorld().With<Controller>(
        owner, [](Controller& controller) noexcept { return controller.PawnHandle(); });
    return controlled ? controlled.Value() : owner;
}

void PathFollowingComponent::StartUsingCustomLink(ObjectHandle link,
                                                  const Vec3d& destination) noexcept {
    // UE StartUsingCustomLink(PFC:1454).
    World& world = GetWorld();
    const ObjectHandle self = Handle();
    if (!currentCustomLink_.IsNull()) {
        Log::Info(LogGameplay, "Force finish custom move using navlink #{Slot}",
                  currentCustomLink_.slot);
        const ObjectHandle previous = currentCustomLink_;
        currentCustomLink_ = {};
        (void)WithPathCustomLink(world, previous, [self](INavLinkCustom& custom) noexcept {
            custom.OnLinkMoveFinished(self);
        });
    }

    bool customMove = false;
    if (!WithPathCustomLink(world, link, [&](INavLinkCustom& custom) noexcept {
            currentCustomLink_ = link;
            customMove = custom.OnLinkMoveStarted(self, destination);
        })) {
        return;
    }

    Log::Info(LogGameplay, "{Kind} navlink #{Slot}",
              customMove ? StringView("Custom move using") : StringView("Notify"), link.slot);
    if (!customMove && currentCustomLink_ == link) {
        currentCustomLink_ = {};
    }
}

void PathFollowingComponent::FinishUsingCustomLink(ObjectHandle link) noexcept {
    // UE FinishUsingCustomLink(PFC:1481).
    if (link.IsNull() || link != currentCustomLink_ || !HasWorld()) {
        return;
    }

    Log::Info(LogGameplay, "Finish custom move using navlink #{Slot}", link.slot);
    currentCustomLink_ = {};
    const ObjectHandle self = Handle();
    (void)WithPathCustomLink(GetWorld(), link, [self](INavLinkCustom& custom) noexcept {
        custom.OnLinkMoveFinished(self);
    });
}

void PathFollowingComponent::UpdatePathSegment() noexcept {
    // UE UpdatePathSegment(PFC:977). link 걷기 중 미룬 새 경로는 link 구간을 벗어나면 받는다
    // (39.5절). 다시 찾기 대기 중에는 옛 점을 계속 따른다(UE와 같다).
    if (hasPendingPath_ && !walkingNavLinkStart_) {
        hasPendingPath_ = false;
        const AiRequestId pending = currentRequestId_;
        ApplyPathUpdate(Move(pendingPath_));
        if (status_ != PathFollowingStatus::Moving || pending != currentRequestId_) {
            return;
        }
    }

    if (!hasPath_ || navMovement_.IsNull() || pathInvalid_) {
        OnPathFinished(PathFollowingResult::FromCode(PathFollowingResultCode::Aborted,
                                                     PathFollowingResultFlags::InvalidPath));
        return;
    }

    if (!HasValidPath()) {
        OnPathFinished(PathFollowingResult::FromCode(PathFollowingResultCode::Aborted,
                                                     PathFollowingResultFlags::InvalidPath));
        return;
    }

    const Optional<Vec3d> feet = AgentFeetLocation();
    if (!feet.HasValue()) {
        // UE PFC:983: 이동 연결이 무효면 InvalidPath로 끝낸다(원점으로 대신하지 않는다).
        Log::Warning(LogGameplay, "Path following lost its movement component");
        OnPathFinished(PathFollowingResult::FromCode(PathFollowingResultCode::Aborted,
                                                     PathFollowingResultFlags::InvalidPath));
        return;
    }

    const Vec3d current = feet.Value();
    const bool canUpdateState = HasMovementAuthority();
    const AiRequestId requestId = currentRequestId_;
    if (canUpdateState && status_ == PathFollowingStatus::Moving) {
        const int64 lastIndex = static_cast<int64>(path_.points.Size()) - 1;
        const bool followingLastSegment = moveSegmentEndIndex_ >= lastIndex;
        if (collidedWithGoal_) {
            OnSegmentFinished();
            OnPathFinished(PathFollowingResult::FromCode(PathFollowingResultCode::Success,
                                                         PathFollowingResultFlags::None));
        } else if (moveSegmentEndIndex_ > preciseCheckStartIndex_ &&
                   HasReachedDestination(current)) {
            OnSegmentFinished();
            OnPathFinished(PathFollowingResult::FromCode(PathFollowingResultCode::Success,
                                                         PathFollowingResultFlags::None));
        } else if (followingLastSegment && moveToGoalOnLastSegment_) {
            // 마지막 구간은 목표 Actor로 간다(부분 경로가 아니면).
            if (!destinationActor_.IsNull() && !path_.partial &&
                !GetWorld().IsPendingDestroy(destinationActor_)) {
                Optional<Vec3d> goal = GoalActorLocation(moveOffset_, nullptr, nullptr);
                if (goal.HasValue()) {
                    // UE는 navigation data가 있으면 늘 filter가 있다(기본 filter).
                    NavigationSystem* const navigation = GetWorld().GetNavigationSystem();
                    if (moveToGoalClampedToNavigation_ && navigation != nullptr) {
                        const NavRaycastResult hit =
                            navigation->Raycast(current, goal.Value(), AgentProperties(),
                                                hasFilter_ ? &filter_ : nullptr);
                        if (hit.hit) {
                            goal = hit.hitLocation;
                        }
                    }

                    currentDestination_ = goal;
                }
            }

            UpdateMoveFocus();
        } else if (HasReachedCurrentTarget(current)) {
            OnSegmentFinished();
            SetMoveSegment(moveSegmentEndIndex_);
        }
    }

    if (canUpdateState && status_ == PathFollowingStatus::Moving &&
        requestId == currentRequestId_) {
        if (UpdateBlockDetection() && IsBlocked()) {
            OnPathFinished(PathFollowingResult::FromCode(PathFollowingResultCode::Blocked,
                                                         PathFollowingResultFlags::None));
        }
    }
}

void PathFollowingComponent::FollowPathSegment(double deltaSeconds) noexcept {
    // UE FollowPathSegment(PFC:1116).
    if (!hasPath_ || navMovement_.IsNull() || !currentDestination_.HasValue()) {
        return;
    }

    const Optional<Vec3d> feet = AgentFeetLocation();
    if (!feet.HasValue()) {
        return;
    }

    const Vec3d current = feet.Value();
    const Vec3d target = currentDestination_.Value();
    decelerating_ = false;
    World& world = GetWorld();
    auto acceleration =
        world.With<NavMovementComponent>(navMovement_, [](NavMovementComponent& movement) noexcept {
            return movement.UseAccelerationForPathFollowing();
        });
    if (!acceleration) {
        return;
    }

    if (acceleration.Value()) {
        currentMoveInput_ = component_checks::SafeNormal(target - current);
        if (stopMovementOnFinish_ && moveSegmentStartIndex_ >= decelerationSegmentIndex_) {
            const Vec3d& pathEnd = path_.points[path_.points.Size() - 1].location;
            const double toEndSquared = DistanceSquared(current, pathEnd);
            if (toEndSquared < cachedBrakingDistance_ * cachedBrakingDistance_) {
                decelerating_ = true;
                const double speedRatio =
                    cachedBrakingDistance_ > 0.0
                        ? math::Clamp(math::Sqrt(toEndSquared) / cachedBrakingDistance_, 0.0, 1.0)
                        : 0.0;
                currentMoveInput_ = currentMoveInput_ * speedRatio;
            }
        }

        Vec3d input = currentMoveInput_;
        if (postProcessMove_.IsBound()) {
            postProcessMove_.Execute(*this, input);
            currentMoveInput_ = input;
        }

        (void)world.With<NavMovementComponent>(
            navMovement_,
            [&](NavMovementComponent& movement) noexcept { movement.RequestPathMove(input); });
    } else if (deltaSeconds != 0.0) {
        Vec3d velocity = (target - current) / deltaSeconds;
        const int64 lastSegmentStart = static_cast<int64>(path_.points.Size()) - 2;
        const bool notFollowingLastSegment = moveSegmentStartIndex_ < lastSegmentStart;
        if (postProcessMove_.IsBound()) {
            postProcessMove_.Execute(*this, velocity);
        }

        (void)world.With<NavMovementComponent>(
            navMovement_, [&](NavMovementComponent& movement) noexcept {
                movement.RequestDirectMove(velocity, notFollowingLastSegment);
            });
    }
}

void PathFollowingComponent::UpdateDecelerationData() noexcept {
    // UE UpdateDecelerationData(PFC:1636).
    if (navMovement_.IsNull() || !stopMovementOnFinish_ || !HasWorld()) {
        return;
    }

    struct Braking {
        double maxSpeed = 0.0;
        double distance = 0.0;
    };

    auto braking = GetWorld().With<NavMovementComponent>(
        navMovement_, [](NavMovementComponent& movement) noexcept {
            Braking value;
            value.maxSpeed = movement.MaxSpeedForNavMovement();
            value.distance = movement.PathFollowingBrakingDistance(value.maxSpeed);
            return value;
        });
    if (!braking) {
        return;
    }

    bool updateSegment = decelerationSegmentIndex_ == NoPathIndex;
    if (braking.Value().maxSpeed != cachedBrakingMaxSpeed_) {
        const double previous = cachedBrakingDistance_;
        cachedBrakingDistance_ = braking.Value().distance;
        cachedBrakingMaxSpeed_ = braking.Value().maxSpeed;
        updateSegment = updateSegment || previous != cachedBrakingDistance_;
    }

    if (updateSegment && hasPath_) {
        decelerationSegmentIndex_ = 0;
        double fromEnd = 0.0;
        for (usize index = path_.points.Size() - 1; index > 0; --index) {
            fromEnd += Distance(path_.points[index].location, path_.points[index - 1].location);
            if (fromEnd > cachedBrakingDistance_) {
                decelerationSegmentIndex_ = static_cast<int64>(index) - 1;
                break;
            }
        }
    }
}

// --- 도착 판정 ---

bool PathFollowingComponent::HasReachedInternal(const Vec3d& goal, double goalRadius,
                                                double goalHalfHeight, const Vec3d& agent,
                                                double threshold,
                                                double agentRadiusMul) const noexcept {
    // UE HasReachedInternal(PFC:1312).
    if (navMovement_.IsNull()) {
        return false;
    }

    double radius = 0.0;
    double halfHeight = 0.0;
    AgentCylinder(radius, halfHeight);
    const double useRadius = threshold + goalRadius + radius * agentRadiusMul;
    if (PathFollowingDistance2DSquared(agent, goal) > useRadius * useRadius) {
        return false;
    }

    const double useHeight = goalHalfHeight + halfHeight * minAgentHalfHeightPct_;
    return math::Abs(goal.z - agent.z) <= useHeight;
}

bool PathFollowingComponent::HasReached(const Vec3d& point, PathFollowingReachMode mode,
                                        double radius) const noexcept {
    // UE HasReached(point — PFC:1163).
    const Optional<Vec3d> feet = AgentFeetLocation();
    const double threshold =
        radius == AiMoveRequest::DefaultAcceptanceRadius ? defaultAcceptanceRadius_ : radius;
    const double agentRadiusMul =
        mode == PathFollowingReachMode::ExactLocation || mode == PathFollowingReachMode::OverlapGoal
            ? 0.0
            : minAgentRadiusPct_;
    return HasReachedInternal(point, 0.0, 0.0, feet.HasValue() ? feet.Value() : Vec3d(), threshold,
                              agentRadiusMul);
}

bool PathFollowingComponent::HasReached(ObjectHandle goal, PathFollowingReachMode mode,
                                        double radius,
                                        bool useNavAgentGoalLocation) const noexcept {
    // UE HasReached(actor — PFC:1178).
    if (goal.IsNull() || !HasWorld() || GetWorld().IsPendingDestroy(goal)) {
        return false;
    }

    World& world = GetWorld();
    auto location =
        world.With<Actor>(goal, [](Actor& actor) noexcept { return actor.ActorLocation(); });
    if (!location) {
        return false;
    }

    Vec3d testPoint = location.Value();
    double goalRadius = 0.0;
    double goalHalfHeight = 0.0;
    const ObjectHandle owner = GetOwner();
    const bool overlapAgentOnly = mode == PathFollowingReachMode::ExactLocation ||
                                  mode == PathFollowingReachMode::OverlapAgent;
    auto pawnGoal = world.With<Pawn>(goal, [&](Pawn& pawn) noexcept {
        Vec3d goalOffset;
        pawn.MoveGoalReachTest(owner, pawn.MoveGoalOffset(owner), goalOffset, goalRadius,
                               goalHalfHeight);
        if (useNavAgentGoalLocation) {
            testPoint = pawn.NavAgentLocation() +
                        PathFollowingActorQuat(world, goal).RotateVector(goalOffset);
        }

        if (overlapAgentOnly) {
            goalRadius = 0.0;
        }
    });
    (void)pawnGoal;
    const Optional<Vec3d> feet = AgentFeetLocation();
    const double threshold =
        radius == AiMoveRequest::DefaultAcceptanceRadius ? defaultAcceptanceRadius_ : radius;
    const double agentRadiusMul =
        mode == PathFollowingReachMode::ExactLocation || mode == PathFollowingReachMode::OverlapGoal
            ? 0.0
            : minAgentRadiusPct_;
    return HasReachedInternal(testPoint, goalRadius, goalHalfHeight,
                              feet.HasValue() ? feet.Value() : Vec3d(), threshold, agentRadiusMul);
}

bool PathFollowingComponent::HasReached(const AiMoveRequest& request) const noexcept {
    // UE HasReached(request — PFC:1218).
    PathFollowingReachMode mode;
    if (request.reachTestIncludesAgentRadius) {
        mode = request.reachTestIncludesGoalRadius ? PathFollowingReachMode::OverlapAgentAndGoal
                                                   : PathFollowingReachMode::OverlapAgent;
    } else {
        mode = request.reachTestIncludesGoalRadius ? PathFollowingReachMode::OverlapGoal
                                                   : PathFollowingReachMode::ExactLocation;
    }

    if (request.IsMoveToActorRequest()) {
        return HasReached(request.goalActor, mode, request.acceptanceRadius);
    }

    return request.goalLocation.HasValue() &&
           HasReached(request.goalLocation.Value(), mode, request.acceptanceRadius);
}

PathFollowingComponent::ReachTarget
PathFollowingComponent::DestinationReachTarget() const noexcept {
    // UE HasReachedDestination(PFC:1229).
    Vec3d goal = path_.points[path_.points.Size() - 1].location;
    double goalRadius = 0.0;
    double goalHalfHeight = 0.0;
    if (!path_.partial && moveToGoalOnLastSegment_) {
        if (currentDestination_.HasValue()) {
            goal = currentDestination_.Value();
        } else if (!destinationActor_.IsNull() && !moveToGoalClampedToNavigation_) {
            // 구간을 아직 고르지 않았으면 목표 Actor의 도착 값이다.
            const Optional<Vec3d> actorGoal =
                GoalActorLocation(moveOffset_, &goalRadius, &goalHalfHeight);
            if (actorGoal.HasValue()) {
                goal = actorGoal.Value();
            }
        }
    }

    ReachTarget target;
    target.goal = goal;
    target.goalRadius = reachTestIncludesGoalRadius_ ? goalRadius : 0.0;
    target.goalHalfHeight = goalHalfHeight;
    target.threshold = FinalAcceptanceRadius();
    target.agentRadiusMul = reachTestIncludesAgentRadius_ ? minAgentRadiusPct_ : 0.0;
    return target;
}

bool PathFollowingComponent::HasReachedDestination(const Vec3d& location) const noexcept {
    const ReachTarget target = DestinationReachTarget();
    return HasReachedInternal(target.goal, target.goalRadius, target.goalHalfHeight, location,
                              target.threshold, target.agentRadiusMul);
}

Optional<PathFollowingReachTest> PathFollowingComponent::ReachTest() const noexcept {
    // UE DebugReachTest(PFC:1393). UE와 달리 실제 판정의 목표와 여유를 쓴다(AID121).
    const Optional<Vec3d> feet = AgentFeetLocation();
    if (status_ != PathFollowingStatus::Moving || !HasValidPath() || !feet.HasValue()) {
        return {};
    }

    ReachTarget target;
    if (moveSegmentEndIndex_ + 1 >= static_cast<int64>(path_.points.Size())) {
        target = DestinationReachTarget();
    } else if (currentDestination_.HasValue()) {
        target.goal = currentDestination_.Value();
        target.threshold = currentAcceptanceRadius_;
        target.agentRadiusMul = CurrentTargetAgentRadiusPct;
    } else {
        return {};
    }

    double agentRadius = 0.0;
    double agentHalfHeight = 0.0;
    AgentCylinder(agentRadius, agentHalfHeight);
    const Vec3d toGoal = target.goal - feet.Value();
    const double length = toGoal.Length();
    PathFollowingReachTest test;
    test.dot = length > 0.0 ? Dot(toGoal, moveSegmentDirection_) / length : 0.0;
    test.distance = math::Sqrt(PathFollowingDistance2DSquared(feet.Value(), target.goal));
    test.height = math::Abs(toGoal.z);
    test.hasPassed = test.dot < 0.0;
    test.isTooFar =
        test.distance > target.threshold + target.goalRadius + agentRadius * target.agentRadiusMul;
    test.isHeightTooFar =
        test.height > target.goalHalfHeight + agentHalfHeight * minAgentHalfHeightPct_;
    return test;
}

bool PathFollowingComponent::HasReachedCurrentTarget(const Vec3d& location) const noexcept {
    // UE HasReachedCurrentTarget(PFC:1265).
    if (navMovement_.IsNull() || !currentDestination_.HasValue()) {
        return false;
    }

    // 다음 구간이 사용자 도착 조건 smart link면 link가 판정한다(UE PFC:1272–1289).
    if (moveSegmentUsesCustomReach_ && hasPath_ && HasWorld()) {
        const usize startIndex = static_cast<usize>(moveSegmentEndIndex_);
        const NavPathPoint& linkStart = path_.points[startIndex];
        if (startIndex + 1 < path_.points.Size()) {
            const NavPathPoint& linkEnd = path_.points[startIndex + 1];
            const ObjectHandle self = Handle();
            bool reached = false;
            if (WithPathCustomLink(
                    GetWorld(), moveSegmentCustomLink_, [&](INavLinkCustom& link) noexcept {
                        reached = link.HasReachedLinkStart(self, location, linkStart, linkEnd);
                    })) {
                return reached;
            }
        } else {
            Log::Error(LogGameplay,
                       "Navigation link {Id} has a start but no end; the custom reach condition "
                       "was skipped",
                       linkStart.customLinkId.value);
        }
    }

    const Vec3d target = currentDestination_.Value();
    const Optional<Vec3d> feet = AgentFeetLocation();
    const Vec3d toTarget = target - (feet.HasValue() ? feet.Value() : Vec3d());
    // 지나쳤으면 닿은 것이다.
    if (Dot(toTarget, moveSegmentDirection_) < 0.0) {
        return true;
    }

    // 모서리를 정확히 돌게 도착 반경 대신 agent 반경의 5%만 더한다.
    return HasReachedInternal(target, 0.0, 0.0, location, currentAcceptanceRadius_,
                              CurrentTargetAgentRadiusPct);
}

double PathFollowingComponent::FinalAcceptanceRadius(const Vec3d* pathEnd) const noexcept {
    // UE GetFinalAcceptanceRadius(PFC:1376 — PathEndOverride).
    if (hasPath_ && path_.partial && !path_.points.IsEmpty() && originalGoalLocation_.HasValue()) {
        const Vec3d& end =
            pathEnd != nullptr ? *pathEnd : path_.points[path_.points.Size() - 1].location;
        const double endToGoal = Distance(end, originalGoalLocation_.Value());
        return math::Max(acceptanceRadius_ - endToGoal, defaultAcceptanceRadius_);
    }

    return acceptanceRadius_;
}

int64 PathFollowingComponent::FindPreciseAcceptanceCheckStartIndex() const noexcept {
    // UE FindPreciseAcceptanceRadiusTestsStartNodeIndex(PFC:1344).
    const double fromEnd = FinalAcceptanceRadius();
    int64 start = NeverPreciseCheck;
    const usize count = path_.points.Size();
    if (count > 1) {
        double sum = 0.0;
        Vec3d previous = path_.points[count - 1].location;
        for (int64 index = static_cast<int64>(count) - 2; index >= 0; --index) {
            const Vec3d& location = path_.points[static_cast<usize>(index)].location;
            sum += Distance(location, previous);
            start = index;
            if (sum > fromEnd) {
                break;
            }

            previous = location;
        }
    }

    return start;
}

// --- 막힘 ---

bool PathFollowingComponent::UpdateBlockDetection() noexcept {
    // UE UpdateBlockDetection(PFC:1587).
    if (!useBlockDetection_ || navMovement_.IsNull() || blockDetectionSampleCount_ == 0 ||
        !HasWorld()) {
        return false;
    }

    const double gameTime = GetWorld().Clock().GameTimeSeconds();
    if (!(gameTime > lastSampleTime_ + blockDetectionInterval_)) {
        return false;
    }

    const Optional<Vec3d> feet = AgentFeetLocation();
    if (!feet.HasValue()) {
        return false;
    }

    lastSampleTime_ = gameTime;
    if (locationSamples_.Size() == nextSampleIndex_) {
        if (!locationSamples_.TryPushBack(feet.Value())) {
            Log::Warning(LogGameplay, "Path following block detection sample allocation failed");
            return false;
        }
    } else {
        locationSamples_[nextSampleIndex_] = feet.Value();
    }

    nextSampleIndex_ = (nextSampleIndex_ + 1) % blockDetectionSampleCount_;
    return true;
}

bool PathFollowingComponent::IsBlocked() const noexcept {
    // UE IsBlocked(PFC:1556).
    if (blockDetectionSampleCount_ == 0 || locationSamples_.Size() != blockDetectionSampleCount_) {
        return false;
    }

    Vec3d center;
    for (const Vec3d& sample : locationSamples_) {
        center += sample;
    }

    center = center / static_cast<double>(locationSamples_.Size());
    const double limitSquared = blockDetectionDistance_ * blockDetectionDistance_;
    for (const Vec3d& sample : locationSamples_) {
        if (DistanceSquared(sample, center) > limitSquared) {
            return false;
        }
    }

    return true;
}

void PathFollowingComponent::ResetBlockDetectionData() noexcept {
    // UE ResetBlockDetectionData(PFC:1624).
    lastSampleTime_ = 0.0;
    nextSampleIndex_ = 0;
    locationSamples_.Clear();
}

Result<void> PathFollowingComponent::SetBlockDetection(double distance, double interval,
                                                       uint32 sampleCount) noexcept {
    // UE SetBlockDetection(PFC:1610).
    if (!PathFollowingFiniteNonNegative(distance) || !PathFollowingFiniteNonNegative(interval)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ChangeField(&PathFollowingComponent::AssignBlockDetectionDistance, distance);
    ChangeField(&PathFollowingComponent::AssignBlockDetectionInterval, interval);
    ChangeField(&PathFollowingComponent::AssignBlockDetectionSampleCount, sampleCount);
    ResetBlockDetectionData();
    return Result<void>::Success();
}

void PathFollowingComponent::SetBlockDetectionState(bool enable) noexcept {
    // UE SetBlockDetectionState(PFC:1618).
    ChangeField(&PathFollowingComponent::AssignUseBlockDetection, enable);
    ResetBlockDetectionData();
}

// --- 설정 ---

Result<void> PathFollowingComponent::SetPreciseReachThreshold(double agentRadiusPct,
                                                              double agentHalfHeightPct) noexcept {
    // UE SetPreciseReachThreshold(PFC:1700).
    if (!PathFollowingFiniteNonNegative(agentRadiusPct) ||
        !PathFollowingFiniteNonNegative(agentHalfHeightPct)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ChangeField(&PathFollowingComponent::AssignMinAgentRadiusPct, agentRadiusPct);
    ChangeField(&PathFollowingComponent::AssignMinAgentHalfHeightPct, agentHalfHeightPct);
    return Result<void>::Success();
}

Result<void> PathFollowingComponent::SetPathPointAcceptanceRadius(double radius) noexcept {
    if (!PathFollowingFiniteNonNegative(radius)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return AssignPathPointAcceptanceRadius(radius);
}

Result<void> PathFollowingComponent::SetNavLinkAcceptanceRadius(double radius) noexcept {
    if (!PathFollowingFiniteNonNegative(radius)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return AssignNavLinkAcceptanceRadius(radius);
}

bool PathFollowingComponent::IsCurrentSegmentNavigationLink() const noexcept {
    // UE IsCurrentSegmentNavigationLink(PFC:1747).
    return hasPath_ && moveSegmentStartIndex_ >= 0 &&
           moveSegmentStartIndex_ < static_cast<int64>(path_.points.Size()) &&
           (path_.points[static_cast<usize>(moveSegmentStartIndex_)].flags &
            NavPathPointOffMeshLink) != 0;
}

// --- 목표·agent ---

void PathFollowingComponent::SetDestinationActor(ObjectHandle actor) noexcept {
    // UE SetDestinationActor(PFC:888): Pawn 목표면 move offset을 묻는다.
    destinationActor_ = actor;
    moveOffset_ = Vec3d();
    if (actor.IsNull() || !HasWorld()) {
        return;
    }

    const ObjectHandle owner = GetOwner();
    auto offset = GetWorld().With<Pawn>(
        actor, [owner](Pawn& pawn) noexcept { return pawn.MoveGoalOffset(owner); });
    if (offset) {
        moveOffset_ = offset.Value();
    }
}

Optional<Vec3d> PathFollowingComponent::GoalActorLocation(const Vec3d& offset, double* goalRadius,
                                                          double* goalHalfHeight) const noexcept {
    // Pawn 목표는 nav agent 위치를 목표 회전으로 offset만큼(반경·반 높이는 MoveGoalReachTest),
    // 아니면 Actor 위치다(UE UpdatePathSegment·HasReachedDestination).
    if (destinationActor_.IsNull() || !HasWorld()) {
        return {};
    }

    World& world = GetWorld();
    const ObjectHandle owner = GetOwner();
    auto pawnGoal = world.With<Pawn>(destinationActor_, [&](Pawn& pawn) noexcept {
        Vec3d reachOffset = offset;
        if (goalRadius != nullptr && goalHalfHeight != nullptr) {
            pawn.MoveGoalReachTest(owner, offset, reachOffset, *goalRadius, *goalHalfHeight);
        }

        return pawn.NavAgentLocation() +
               PathFollowingActorQuat(world, destinationActor_).RotateVector(reachOffset);
    });
    if (pawnGoal) {
        return pawnGoal.Value();
    }

    auto location = world.With<Actor>(destinationActor_,
                                      [](Actor& actor) noexcept { return actor.ActorLocation(); });
    if (!location) {
        return {};
    }

    return location.Value() + PathFollowingActorQuat(world, destinationActor_).RotateVector(offset);
}

bool PathFollowingComponent::HasMovementAuthority() const noexcept {
    // UE HasMovementAuthority: 연결이 없으면 참, 있으면 CanStopPathFollowing.
    if (navMovement_.IsNull() || !HasWorld()) {
        return true;
    }

    auto canStop = GetWorld().With<NavMovementComponent>(
        navMovement_,
        [](NavMovementComponent& movement) noexcept { return movement.CanStopPathFollowing(); });
    return !canStop || canStop.Value();
}

Optional<Vec3d> PathFollowingComponent::AgentFeetLocation() const noexcept {
    if (navMovement_.IsNull() || !HasWorld()) {
        return {};
    }

    auto feet = GetWorld().With<NavMovementComponent>(
        navMovement_,
        [](NavMovementComponent& movement) noexcept { return movement.FeetLocation(); });
    return feet ? feet.Value() : Optional<Vec3d>();
}

Optional<Vec3d> PathFollowingComponent::AgentNavLocation() const noexcept {
    // UE GetNavAgentLocation — 이동 컴포넌트 소유 Pawn.
    if (navMovement_.IsNull() || !HasWorld()) {
        return {};
    }

    World& world = GetWorld();
    auto owner = world.With<NavMovementComponent>(
        navMovement_, [](NavMovementComponent& movement) noexcept { return movement.GetOwner(); });
    if (!owner) {
        return {};
    }

    auto location = world.With<Pawn>(owner.Value(),
                                     [](Pawn& pawn) noexcept { return pawn.NavAgentLocation(); });
    return location ? location.Value() : Optional<Vec3d>();
}

NavAgentProperties PathFollowingComponent::AgentProperties() const noexcept {
    if (navMovement_.IsNull() || !HasWorld()) {
        return {};
    }

    auto properties = GetWorld().With<NavMovementComponent>(
        navMovement_, [](NavMovementComponent& movement) noexcept {
            return movement.NavAgentPropertiesForPaths();
        });
    return properties ? properties.Value() : NavAgentProperties{};
}

void PathFollowingComponent::AgentCylinder(double& radius, double& halfHeight) const noexcept {
    radius = 0.0;
    halfHeight = 0.0;
    if (navMovement_.IsNull() || !HasWorld()) {
        return;
    }

    auto read = GetWorld().With<NavMovementComponent>(
        navMovement_, [&](NavMovementComponent& movement) noexcept {
            movement.SimpleCollisionCylinder(radius, halfHeight);
        });
    (void)read;
}

// --- 경로 관찰(39.5절) ---

void PathFollowingComponent::WatchCurrentPath() noexcept {
    // UE EnableRecalculationOnInvalidation — 통로가 빈 직선 경로는 내비 바뀜과 상관없다.
    if (!hasRepathQuery_ || !hasPath_ || path_.corridor.IsEmpty() || !HasWorld()) {
        return;
    }

    World& world = GetWorld();
    NavigationSystem* const navigation = world.GetNavigationSystem();
    if (navigation == nullptr) {
        return;
    }

    World* const owner = &world;
    const ObjectHandle self = Handle();
    repathQuery_.filter = hasFilter_ ? &filter_ : nullptr;
    watchId_ = navigation->WatchPath(
        path_,
        NavPathWatchDelegate::CreateLambda([owner, self](NavPathWatchId id, NavPathEvent event,
                                                         const NavPathResult* result) noexcept {
            auto delivered = owner->With<PathFollowingComponent>(
                self, [&](PathFollowingComponent& component) noexcept {
                    component.OnWatchedPathEvent(id, event, result);
                });
            (void)delivered;
        }),
        &repathQuery_);
}

void PathFollowingComponent::UnwatchCurrentPath() noexcept {
    if (watchId_ != InvalidNavPathWatchId && HasWorld()) {
        NavigationSystem* const navigation = GetWorld().GetNavigationSystem();
        if (navigation != nullptr) {
            (void)navigation->UnwatchPath(watchId_);
        }
    }

    watchId_ = InvalidNavPathWatchId;
    waitingForRepath_ = false;
}

void PathFollowingComponent::OnWatchedPathEvent(NavPathWatchId id, NavPathEvent event,
                                                const NavPathResult* result) noexcept {
    // UE OnPathEvent(PFC:263). 끝 알림은 다음 경로 추종 Tick이 낸다.
    if (id == InvalidNavPathWatchId || id != watchId_) {
        return;
    }

    switch (event) {
    case NavPathEvent::Invalidated:
        if (hasRepathQuery_) {
            waitingForRepath_ = true;
        } else {
            // 다시 찾기 질의가 없는 관찰은 Navigation이 끝냈다.
            watchId_ = InvalidNavPathWatchId;
            pathInvalid_ = true;
        }

        break;
    case NavPathEvent::Repathed:
        waitingForRepath_ = false;
        if (result == nullptr || result->path.points.Size() < 2) {
            UnwatchCurrentPath();
            pathInvalid_ = true;
            break;
        }

        if (auto copied = pendingPath_.TryCopyFrom(result->path); !copied) {
            Log::Warning(LogGameplay,
                         "Path following could not copy the repathed path (OutOfMemory); the move "
                         "is aborted");
            UnwatchCurrentPath();
            pathInvalid_ = true;
            break;
        }

        // link 시작 구간을 걷는 중이면 그 구간을 벗어날 때 받는다(UE ShouldPostponePathUpdates).
        if (walkingNavLinkStart_) {
            hasPendingPath_ = true;
        } else {
            hasPendingPath_ = false;
            ApplyPathUpdate(Move(pendingPath_));
        }

        break;
    case NavPathEvent::RepathFailed:
        // Navigation이 관찰을 끝냈다.
        watchId_ = InvalidNavPathWatchId;
        waitingForRepath_ = false;
        pathInvalid_ = true;
        break;
    }
}

void PathFollowingComponent::ApplyPathUpdate(NavPath&& path) noexcept {
    path_ = Move(path);
    hasPath_ = true;
    ++pathUpdateSerial_;
    if (observingGoal_) {
        const Optional<Vec3d> observed = GoalObservedLocation();
        if (observed.HasValue()) {
            goalLocationAtPath_ = observed.Value();
        }
    }

    if (!HandlePathUpdateEvent()) {
        pathInvalid_ = true;
    }
}

bool PathFollowingComponent::HandlePathUpdateEvent() noexcept {
    // UE HandlePathUpdateEvent(PFC:296).
    if (status_ == PathFollowingStatus::Idle || !HasValidPath()) {
        return false;
    }

    if (!destinationActor_.IsNull()) {
        const Optional<Vec3d> goal = GoalActorLocation(moveOffset_, nullptr, nullptr);
        if (goal.HasValue()) {
            originalGoalLocation_ = goal;
        }
    }

    if (originalGoalLocation_.HasValue()) {
        preciseCheckStartIndex_ = FindPreciseAcceptanceCheckStartIndex();
    }

    const AiRequestId requestId = currentRequestId_;
    OnPathUpdated();
    // hook이 새 요청을 했으면 그 요청이 상태를 정했다.
    if (requestId != currentRequestId_) {
        return true;
    }

    // 감속 구간은 새 경로 점 번호로 다시 센다(39.5절 — UE는 옛 값을 둔다).
    decelerationSegmentIndex_ = NoPathIndex;
    UpdateDecelerationData();
    if (status_ == PathFollowingStatus::Moving) {
        SetMoveSegment(DetermineStartingPathPoint(&path_));
    }

    return true;
}

void PathFollowingComponent::UpdateWatchedPathEnds() noexcept {
    // UE 다시 찾기 질의의 시작·끝 갱신(ND:69–89).
    if (watchId_ == InvalidNavPathWatchId || !HasWorld()) {
        return;
    }

    NavigationSystem* const navigation = GetWorld().GetNavigationSystem();
    if (navigation == nullptr) {
        return;
    }

    const Optional<Vec3d> start = AgentNavLocation();
    if (start.HasValue()) {
        (void)navigation->SetWatchedPathStart(watchId_, start.Value());
    }

    if (!destinationActor_.IsNull() && !GetWorld().IsPendingDestroy(destinationActor_)) {
        const Optional<Vec3d> end = GoalActorLocation(moveOffset_, nullptr, nullptr);
        if (end.HasValue()) {
            (void)navigation->SetWatchedPathEnd(watchId_, end.Value());
        }
    }
}

Optional<Vec3d> PathFollowingComponent::GoalObservedLocation() const noexcept {
    // UE TickPathObservation(NavigationPath.cpp:160).
    if (destinationActor_.IsNull() || !HasWorld()) {
        return {};
    }

    World& world = GetWorld();
    auto pawnLocation = world.With<Pawn>(
        destinationActor_, [](Pawn& pawn) noexcept { return pawn.NavAgentLocation(); });
    if (pawnLocation) {
        return pawnLocation.Value();
    }

    auto location = world.With<Actor>(destinationActor_,
                                      [](Actor& actor) noexcept { return actor.ActorLocation(); });
    return location ? location.Value() : Optional<Vec3d>();
}

void PathFollowingComponent::ObserveGoalActor(double deltaSeconds) noexcept {
    // UE ANavigationData::TickActor 관찰(ND:286) — 컴포넌트마다 간격을 센다(ERD125).
    if (!observingGoal_ || !HasWorld()) {
        return;
    }

    World& world = GetWorld();
    if (destinationActor_.IsNull() || world.IsPendingDestroy(destinationActor_)) {
        observingGoal_ = false;
        return;
    }

    goalObservationElapsed_ += deltaSeconds;
    // link 걷기 중에는 미루고 다음 Tick에 다시 본다(UE ShouldPostponePathUpdates).
    if (goalObservationElapsed_ < GoalObservationInterval || walkingNavLinkStart_) {
        return;
    }

    goalObservationElapsed_ = 0.0;
    const Optional<Vec3d> observed = GoalObservedLocation();
    if (!observed.HasValue()) {
        observingGoal_ = false;
        return;
    }

    if (DistanceSquared(observed.Value(), goalLocationAtPath_) <=
        GoalObservationTetherDistance * GoalObservationTetherDistance) {
        return;
    }

    const Optional<Vec3d> start = AgentNavLocation();
    const Optional<Vec3d> end = GoalActorLocation(moveOffset_, nullptr, nullptr);
    if (!start.HasValue() || !end.HasValue()) {
        return;
    }

    repathQuery_.start = start.Value();
    repathQuery_.end = end.Value();
    repathQuery_.filter = hasFilter_ ? &filter_ : nullptr;
    // 직선 경로는 새 직선 경로다(UE AAbstractNavData 다시 찾기).
    if (path_.corridor.IsEmpty()) {
        NavPath straight = Move(path_);
        straight.points.Clear();
        straight.partial = false;
        if (!straight.points.TryPushBack(NavPathPoint{start.Value()}) ||
            !straight.points.TryPushBack(NavPathPoint{end.Value()})) {
            Log::Warning(LogGameplay, "Path following could not build the straight repath "
                                      "(OutOfMemory); the move is aborted");
            path_ = Move(straight);
            pathInvalid_ = true;
            return;
        }

        hasPendingPath_ = false;
        ApplyPathUpdate(Move(straight));
        return;
    }

    NavigationSystem* const navigation = world.GetNavigationSystem();
    if (navigation == nullptr) {
        pathInvalid_ = true;
        return;
    }

    NavPathResult found = navigation->FindPath(repathQuery_, AgentProperties());
    if (found.result != NavQueryResult::Success || found.path.points.Size() < 2) {
        UnwatchCurrentPath();
        pathInvalid_ = true;
        return;
    }

    UnwatchCurrentPath();
    hasPendingPath_ = false;
    const AiRequestId requestId = currentRequestId_;
    ApplyPathUpdate(Move(found.path));
    if (requestId == currentRequestId_ && !pathInvalid_) {
        WatchCurrentPath();
    }
}

// --- 이동 컴포넌트 hook ---

void PathFollowingComponent::OnUnableToMove(ObjectHandle instigator) noexcept {
    // UE OnUnableToMove(PFC:1926).
    AbortMove(instigator, PathFollowingResultFlags::MovementStop);
}

void PathFollowingComponent::OnStartedFalling() noexcept {
    // UE OnStartedFalling(PFC:1931).
    walkingNavLinkStart_ = false;
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> PathFollowingComponent::SettleEditedField(Guid field) noexcept {
    using Type = GeneratedType<PathFollowingComponent>;
    if (field == Type::NotifyId<&PathFollowingComponent::minAgentRadiusPct_>()) {
        return AssignMinAgentRadiusPct(math::Max(minAgentRadiusPct_, 0.0));
    }

    if (field == Type::NotifyId<&PathFollowingComponent::minAgentHalfHeightPct_>()) {
        return AssignMinAgentHalfHeightPct(math::Max(minAgentHalfHeightPct_, 0.0));
    }

    if (field == Type::NotifyId<&PathFollowingComponent::blockDetectionDistance_>()) {
        return AssignBlockDetectionDistance(math::Max(blockDetectionDistance_, 0.0));
    }

    if (field == Type::NotifyId<&PathFollowingComponent::blockDetectionInterval_>()) {
        return AssignBlockDetectionInterval(math::Max(blockDetectionInterval_, 0.0));
    }

    if (field == Type::NotifyId<&PathFollowingComponent::pathPointAcceptanceRadius_>()) {
        return AssignPathPointAcceptanceRadius(math::Max(pathPointAcceptanceRadius_, 0.0));
    }

    if (field == Type::NotifyId<&PathFollowingComponent::navLinkAcceptanceRadius_>()) {
        return AssignNavLinkAcceptanceRadius(math::Max(navLinkAcceptanceRadius_, 0.0));
    }

    return PathFollowingAgentComponent::SettleEditedField(field);
}
#endif

} // namespace rocks
