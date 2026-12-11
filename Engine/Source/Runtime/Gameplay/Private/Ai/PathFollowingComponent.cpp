#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Ai/PathFollowingComponent.generated.h>
#include <Gameplay/Ai/PathFollowingComponent.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/Controller.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Movement/MovementComponent.generated.h>
#include <World/Movement/NavMovementComponent.generated.h>
#include <World/Movement/NavMovementComponent.h>
#include <World/Movement/PathFollowingAgentComponent.generated.h>
#include <World/World.h>

// 경로 추종 컴포넌트다(UE UPathFollowingComponent — Docs/Design/EngineRuntime 39.4절). CR39b는
// 이동 연결·요청 id·끝내기·상태·move focus, CR39c는 요청·구간·도착 판정을 맡는다.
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

} // namespace

PathFollowingComponent::PathFollowingComponent(Allocator& allocator) noexcept
    : PathFollowingAgentComponent(allocator), requestFinished(allocator) {
    // UE bTickComponentOnlyWhenMoving: Tick은 등록하되 Moving일 때만 켠다(SetStatus).
    PrimaryTick().tick = true;
    (void)SetTickEnabled(false);
}

PathFollowingComponent::~PathFollowingComponent() noexcept = default;

Result<void> PathFollowingComponent::OnRegister() noexcept {
    (void)SetTickEnabled(status_ == PathFollowingStatus::Moving);
    return PathFollowingAgentComponent::OnRegister();
}

// --- 이동 연결 ---

void PathFollowingComponent::Initialize() noexcept {
    // UE Initialize(PFC:642) — UpdateCachedComponents.
    (void)UpdateMovementComponent(true);
}

void PathFollowingComponent::Cleanup() noexcept {
    // UE Cleanup(PFC:648).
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
            SetNavMovement(FirstNavMovementOf(world, pawn));
        }
    }

    return !navMovement_.IsNull();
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

    auto bound =
        world.With<NavMovementComponent>(movement, [&](NavMovementComponent& value) noexcept {
            defaultAcceptanceRadius_ =
                static_cast<double>(value.NavAgentPropertiesForPaths().radius) *
                DefaultAcceptanceRadiusRatio;
            value.SetPathFollowingAgent(self);
        });
    if (bound) {
        navMovement_ = movement;
    }
}

// --- 요청 끝내기 ---

void PathFollowingComponent::AbortMove(ObjectHandle instigator, uint16 flags, AiRequestId id,
                                       PathFollowingVelocityMode velocityMode) noexcept {
    // UE AbortMove(PFC:458).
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
    // UE RequestMoveWithImmediateFinish(PFC:469).
    stopMovementOnFinish_ = velocityMode == PathFollowingVelocityMode::Reset;
    if (status_ != PathFollowingStatus::Idle) {
        OnPathFinished(PathFollowingResult::FromCode(PathFollowingResultCode::Aborted,
                                                     PathFollowingResultFlags::NewRequest));
    }

    const AiRequestId id = StoreRequestId();
    OnPathFinished(PathFollowingResult::FromCode(code, PathFollowingResultFlags::None));
    return id;
}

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
    // UE OnPathFinished(PFC:578): 부분 경로 판정은 경로가 들어오는 CR39c가 더한다.
    lastMoveReachedGoal_ = result.IsSuccess();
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
    }
}

bool PathFollowingComponent::ShouldStopMovementOnPathFinished() const noexcept {
    // UE ShouldStopMovementOnPathFinished(PFC:621).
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
    // UE Reset(PFC:801).
    destinationActor_ = {};
    currentDestination_ = {};
    moveSegmentDirection_ = Vec3d();
    acceptanceRadius_ = defaultAcceptanceRadius_;
    reachTestIncludesAgentRadius_ = true;
    reachTestIncludesGoalRadius_ = true;
    collidedWithGoal_ = false;
    walkingNavLinkStart_ = false;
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

// --- 이동 컴포넌트 hook ---

void PathFollowingComponent::OnUnableToMove(ObjectHandle instigator) noexcept {
    // UE OnUnableToMove(PFC:1926).
    AbortMove(instigator, PathFollowingResultFlags::MovementStop);
}

void PathFollowingComponent::OnStartedFalling() noexcept {
    // UE OnStartedFalling(PFC:1931).
    walkingNavLinkStart_ = false;
}

} // namespace rocks
