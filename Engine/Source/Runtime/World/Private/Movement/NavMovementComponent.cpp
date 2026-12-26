#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <World/Component.generated.h>
#include <World/ComponentValueChecks.h>
#include <World/Movement/MovementComponent.generated.h>
#include <World/Movement/NavMovementComponent.generated.h>
#include <World/Movement/NavMovementComponent.h>
#include <World/Movement/PathFollowingAgentComponent.generated.h>
#include <World/Movement/PathFollowingAgentComponent.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Primitives/CapsuleComponent.generated.h>
#include <World/Primitives/CapsuleComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <World/WorldLog.h>

// NavMovementComponent다(UE UNavMovementComponent — Docs/Design/EngineRuntime 34.7절, CM12c).
namespace rocks {

NavMovementComponent::NavMovementComponent(Allocator& allocator) noexcept
    : MovementComponent(allocator) {
    // UE UNavMovementComponent 생성자(NavMovementComponent.cpp:23): 경로 추종 이동은 물리 볼륨을
    // 추적한다(Docs/Design/EngineRuntime 35.14절).
    SetComponentShouldUpdatePhysicsVolume(true);
}

#if ROCKS_WITH_EDITOR_DATA
namespace {

// 편집한 값을 setter가 받는 값으로 옮긴다.
NavMovementProperties SettledProperties(NavMovementProperties properties) noexcept {
    properties.fixedPathBrakingDistance = math::Max(properties.fixedPathBrakingDistance, 0.0f);
    return properties;
}

// 음수 크기는 모름으로 둔다(소유 Actor의 충돌에서 잰다).
NavAgentProperties SettledAgent(NavAgentProperties agent) noexcept {
    agent.radius = agent.radius < 0.0f ? NavAgentProperties::UnknownSize : agent.radius;
    agent.height = agent.height < 0.0f ? NavAgentProperties::UnknownSize : agent.height;
    return agent;
}

} // namespace
#endif

Result<void>
NavMovementComponent::SetNavMovementProperties(const NavMovementProperties& properties) noexcept {
    if (!math::IsFinite(properties.fixedPathBrakingDistance) ||
        properties.fixedPathBrakingDistance < 0.0f) {
        return component_checks::Invalid();
    }

    return AssignNavMovementProperties(properties);
}

void NavMovementComponent::RequestDirectMove(const Vec3d& moveVelocity, bool) noexcept {
    // UE RequestDirectMove(NavMovementComponent.cpp:132). 비유한 속도는 버리고 알린다(UE는 그대로
    // 대입한다 — 34.10절).
    if (!SetVelocity(moveVelocity)) {
        Log::Warning(LogWorld, "Ignored non-finite direct move velocity");
    }
}

void NavMovementComponent::RequestPathMove(const Vec3d&) noexcept {
    // UE RequestPathMove(:137): 기반은 아무것도 하지 않는다.
}

Result<void>
NavMovementComponent::SetNavAgentProperties(const NavAgentProperties& properties) noexcept {
    const auto validSize = [](float value) noexcept {
        return math::IsFinite(value) && (value >= 0.0f || value == NavAgentProperties::UnknownSize);
    };
    if (!validSize(properties.radius) || !validSize(properties.height)) {
        return component_checks::Invalid();
    }

    return AssignNavAgentProperties(properties);
}

NavAgentProperties NavMovementComponent::NavAgentPropertiesForPaths() const noexcept {
    // UE UpdateNavAgent(NavMovementComponent.cpp:106–130): capsule이면 scale 적용 반경·반 높이
    // × 2, 아니면 소유 Actor 충돌 원기둥.
    NavAgentProperties properties = navAgentProperties_;
    if (!navMovementProperties_.updateNavAgentWithOwnersCollision || !HasWorld()) {
        return properties;
    }

    World& world = GetWorld();
    auto root =
        world.With<Actor>(GetOwner(), [](Actor& owner) noexcept { return owner.RootComponent(); });
    if (!root) {
        return properties;
    }

    auto capsule =
        world.With<CapsuleComponent>(root.Value(), [&](CapsuleComponent& shape) noexcept {
            properties.radius = shape.ScaledCapsuleRadius();
            properties.height = shape.ScaledCapsuleHalfHeight() * 2.0f;
        });
    if (!capsule) {
        double radius = 0.0;
        double halfHeight = 0.0;
        SimpleCollisionCylinder(radius, halfHeight);
        properties.radius = static_cast<float>(radius);
        properties.height = static_cast<float>(halfHeight * 2.0);
    }

    return properties;
}

Optional<Vec3d> NavMovementComponent::FeetLocation() const noexcept {
    // UE GetActorFeetLocation(NavMovementComponent.h:104).
    if (UpdatedComponent().IsNull() || !HasWorld()) {
        return {};
    }

    auto feet =
        GetWorld().With<SceneComponent>(UpdatedComponent(), [](SceneComponent& scene) noexcept {
            return scene.WorldLocation() - Vec3d(0.0, 0.0, scene.Bounds().boxExtent.z);
        });
    if (!feet) {
        return {};
    }

    return feet.Value();
}

void NavMovementComponent::SimpleCollisionCylinder(double& radius,
                                                   double& halfHeight) const noexcept {
    radius = 0.0;
    halfHeight = 0.0;
    if (!HasWorld()) {
        return;
    }

    auto owner = GetWorld().With<Actor>(GetOwner(), [&](Actor& actor) noexcept {
        actor.SimpleCollisionCylinder(radius, halfHeight);
    });
    (void)owner;
}

double NavMovementComponent::PathFollowingBrakingDistance(double maxSpeed) const noexcept {
    return navMovementProperties_.useFixedBrakingDistanceForPaths
               ? static_cast<double>(navMovementProperties_.fixedPathBrakingDistance)
               : maxSpeed;
}

void NavMovementComponent::SetFixedBrakingDistance(float distance) noexcept {
    // UE SetFixedBrakingDistance(NavMovementInterface.cpp:43): UE_KINDA_SMALL_NUMBER보다 클 때만.
    if (math::IsFinite(distance) && distance > FixedBrakingDistanceMinimum) {
        navMovementProperties_.useFixedBrakingDistanceForPaths = true;
        navMovementProperties_.fixedPathBrakingDistance = distance;
    }
}

void NavMovementComponent::StopMovementImmediately() noexcept {
    MovementComponent::StopMovementImmediately();
    StopActiveMovement();
}

void NavMovementComponent::StopActiveMovement() noexcept {
    if (!navMovementProperties_.stopMovementAbortPaths || pathFollowingAgent_.IsNull() ||
        !HasWorld()) {
        return;
    }

    const ObjectHandle self = Handle();
    auto notified = GetWorld().With<PathFollowingAgentComponent>(
        pathFollowingAgent_,
        [self](PathFollowingAgentComponent& agent) noexcept { agent.OnUnableToMove(self); });
    (void)notified;
}

void NavMovementComponent::NotifyPathFollowingStartedFalling() noexcept {
    if (pathFollowingAgent_.IsNull() || !HasWorld()) {
        return;
    }

    auto notified = GetWorld().With<PathFollowingAgentComponent>(
        pathFollowingAgent_,
        [](PathFollowingAgentComponent& agent) noexcept { agent.OnStartedFalling(); });
    (void)notified;
}

void NavMovementComponent::NotifyPathFollowingLanded() noexcept {
    if (pathFollowingAgent_.IsNull() || !HasWorld()) {
        return;
    }

    auto notified = GetWorld().With<PathFollowingAgentComponent>(
        pathFollowingAgent_, [](PathFollowingAgentComponent& agent) noexcept { agent.OnLanded(); });
    (void)notified;
}

void NavMovementComponent::StopMovementKeepPathing() noexcept {
    // UE StopMovementKeepPathing(:23–29): 경로 추종 알림 없이 멈춘다.
    const bool abortPaths = navMovementProperties_.stopMovementAbortPaths;
    navMovementProperties_.stopMovementAbortPaths = false;
    StopMovementImmediately();
    navMovementProperties_.stopMovementAbortPaths = abortPaths;
}

uint32 NavMovementComponent::RemapRegenerationHandles(ActorRegenerationRemap remap,
                                                      void* user) noexcept {
    // 경로 추종 쪽의 되돌림 handle(navMovement_)은 그 모듈이 옮긴다.
    const uint32 changed = RemapRegenerationHandle(pathFollowingAgent_, remap, user);
    return changed + MovementComponent::RemapRegenerationHandles(remap, user);
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> NavMovementComponent::SettleEditedField(Guid field) noexcept {
    using Type = GeneratedType<NavMovementComponent>;
    if (field == Type::NotifyId<&NavMovementComponent::navMovementProperties_>()) {
        return AssignNavMovementProperties(SettledProperties(navMovementProperties_));
    }

    if (field == Type::NotifyId<&NavMovementComponent::navAgentProperties_>()) {
        return AssignNavAgentProperties(SettledAgent(navAgentProperties_));
    }

    return MovementComponent::SettleEditedField(field);
}
#endif

} // namespace rocks
