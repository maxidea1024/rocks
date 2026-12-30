#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <World/Actor.generated.h>
#include <World/Physics/QueryFilter.h>
#include <World/Physics/QueryParams.h>
#include <World/Physics/WorldCollision.h>
#include <World/Primitives/CapsuleComponent.generated.h>
#include <World/Primitives/CapsuleComponent.h>

// 눈 시점과 시야 검사다(Docs/Design/AiRuntime 9.3·9.4절 — UE AController::LineOfSightTo,
// AAIController::LineOfSightTo).
namespace rocks {

namespace {

// AiController 옆 점 trace를 건너뛸 반경² / 거리² 비다(UE AIController.cpp:375).
constexpr double SightSideCheckMinimumRatio = 0.0001;
// 옆 점 수다(UE Points[4]).
constexpr usize SightSidePointCount = 4;
// 시야 trace가 맞지 않을 Actor 수다(조종 Pawn·대상).
constexpr usize SightIgnoredActorCount = 2;

} // namespace

bool Pawn::ActorEyesViewPoint(Vec3d& location, Rotator<double>& rotation) const noexcept {
    // UE APawn::GetActorEyesViewPoint(Pawn.cpp:998): 눈 위치와 view rotation(control rotation).
    location = PawnViewLocation();
    if (HasWorld() && !controller_.IsNull()) {
        auto control = GetWorld().With<Controller>(
            controller_, [](Controller& value) noexcept { return value.ControlRotation(); });
        if (control) {
            rotation = control.Value();
            return true;
        }
    }

    Vec3d actorLocation;
    return Actor::ActorEyesViewPoint(actorLocation, rotation);
}

bool Controller::ActorEyesViewPoint(Vec3d& location, Rotator<double>& rotation) const noexcept {
    // UE AController::GetActorEyesViewPoint(Controller.cpp:709): Pawn이 없으면 시점이 없다.
    if (PawnHandle().IsNull() || !HasWorld()) {
        return false;
    }

    Vec3d eye;
    Rotator<double> facing;
    auto viewed = GetWorld().With<Actor>(
        PawnHandle(), [&](Actor& pawn) noexcept { return pawn.ActorEyesViewPoint(eye, facing); });
    if (!viewed || !viewed.Value()) {
        return false;
    }

    location = eye;
    rotation = facing;
    return true;
}

bool Controller::IsSightBlocked(const Vec3d& viewPoint, const Vec3d& target,
                                ObjectHandle other) const noexcept {
    const ObjectHandle ignored[SightIgnoredActorCount] = {PawnHandle(), other};
    QueryParams params;
    params.traceTag = "LineOfSight";
    // UE Controller.cpp:270·AIController.cpp:327 bTraceComplex = true.
    params.traceComplex = true;
    params.ignoreActors = Span<const ObjectHandle>(ignored, SightIgnoredActorCount);
    return LineTraceTest(GetWorld(), viewPoint, target,
                         QueryFilter::ByChannel(CollisionChannel::Visibility), params);
}

Controller::SightProbe Controller::ProbeLineOfSight(ObjectHandle other,
                                                    const Optional<Vec3d>& viewPoint,
                                                    SightProbeState& state) const noexcept {
    if (other.IsNull() || !HasWorld()) {
        return SightProbe::Hidden;
    }

    World& world = GetWorld();
    // other가 살아 있는 Actor인지와 겨눌 점·위치·충돌 원기둥·root를 한 번에 읽는다.
    Vec3d targetLocation;
    ObjectHandle otherRoot;
    auto read = world.With<Actor>(other, [&](Actor& actor) noexcept {
        targetLocation = actor.TargetLocation(PawnHandle());
        state.otherLocation = actor.ActorLocation();
        actor.SimpleCollisionCylinder(state.radius, state.halfHeight);
        otherRoot = actor.RootComponent();
    });
    if (!read) {
        return SightProbe::Hidden;
    }

    if (viewPoint.HasValue()) {
        state.viewPoint = viewPoint.Value();
    } else {
        Rotator<double> facing;
        if (!ActorEyesViewPoint(state.viewPoint, facing)) {
            return SightProbe::Hidden;
        }
    }

    if (!IsSightBlocked(state.viewPoint, targetLocation, other)) {
        return SightProbe::Visible;
    }

    // Pawn도 capsule root도 아니면 trace할 점이 맞지 않을 수 있어 더 보지 않는다(UE).
    const bool otherIsPawn = static_cast<bool>(world.With<Pawn>(other, [](Pawn&) noexcept {}));
    const bool capsuleRoot =
        !otherRoot.IsNull() && static_cast<bool>(world.With<CapsuleComponent>(
                                   otherRoot, [](CapsuleComponent&) noexcept {}));
    if (!otherIsPawn && !capsuleRoot) {
        return SightProbe::Hidden;
    }

    state.distanceSquared = (state.otherLocation - state.viewPoint).LengthSquared();
    if (state.distanceSquared > FarSightThreshold * FarSightThreshold) {
        return SightProbe::Hidden;
    }

    if (!otherIsPawn && state.distanceSquared > NearSightThreshold * NearSightThreshold) {
        return SightProbe::Hidden;
    }

    return SightProbe::Continue;
}

bool Controller::LineOfSightTo(ObjectHandle other, Optional<Vec3d> viewPoint,
                               bool alternateChecks) const noexcept {
    // UE AController::LineOfSightTo(Controller.cpp:257).
    (void)alternateChecks;
    SightProbeState state;
    const SightProbe probe = ProbeLineOfSight(other, viewPoint, state);
    if (probe != SightProbe::Continue) {
        return probe == SightProbe::Visible;
    }

    // 머리까지 본다.
    return !IsSightBlocked(state.viewPoint, state.otherLocation + Vec3d(0.0, 0.0, state.halfHeight),
                           other);
}

bool AiController::LineOfSightTo(ObjectHandle other, Optional<Vec3d> viewPoint,
                                 bool alternateChecks) const noexcept {
    // UE AAIController::LineOfSightTo(AIController.cpp:309).
    SightProbeState state;
    const SightProbe probe = ProbeLineOfSight(other, viewPoint, state);
    if (probe != SightProbe::Continue) {
        return probe == SightProbe::Visible;
    }

    if (!alternateChecks || !losFlag) {
        // 머리까지 본다.
        if (!IsSightBlocked(state.viewPoint,
                            state.otherLocation + Vec3d(0.0, 0.0, state.halfHeight), other)) {
            return true;
        }
    }

    if (skipExtraLosChecks || (alternateChecks && !losFlag)) {
        return false;
    }

    // 폭이 거리에 비해 작으면 옆을 보지 않는다(거리 0이면 UE 나눗셈이 무한대라 계속 본다).
    const double sideDistanceSquared = (state.otherLocation - state.viewPoint).LengthSquared();
    if (sideDistanceSquared > 0.0 &&
        state.radius * state.radius / sideDistanceSquared < SightSideCheckMinimumRatio) {
        return false;
    }

    // 옆 네 점 중 두 점을 본다. 고르는 반복문은 UE를 그대로 옮긴다(Docs/Design/AiRuntime 9.15절 7
    // — UE 식은 가장 먼·가까운 점을 정확히 고르지 않는다).
    const double radius = state.radius;
    const Vec3d points[SightSidePointCount] = {
        state.otherLocation - Vec3d(radius, -radius, 0.0),
        state.otherLocation + Vec3d(radius, radius, 0.0),
        state.otherLocation - Vec3d(radius, radius, 0.0),
        state.otherLocation + Vec3d(radius, -radius, 0.0),
    };
    usize indexMin = 0;
    usize indexMax = 0;
    double currentMax = (points[0] - state.viewPoint).LengthSquared();
    double currentMin = currentMax;
    for (usize index = 1; index < SightSidePointCount; ++index) {
        const double nextSize = (points[index] - state.viewPoint).LengthSquared();
        if (nextSize > currentMin) {
            currentMin = nextSize;
            indexMax = index;
        } else if (nextSize < currentMax) {
            currentMax = nextSize;
            indexMin = index;
        }
    }

    for (usize index = 0; index < SightSidePointCount; ++index) {
        if (index != indexMin && index != indexMax &&
            !IsSightBlocked(state.viewPoint, points[index], other)) {
            return true;
        }
    }

    return false;
}

} // namespace rocks
