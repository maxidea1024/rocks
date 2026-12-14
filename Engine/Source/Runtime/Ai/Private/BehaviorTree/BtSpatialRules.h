#pragma once

#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Optional.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Object/ObjectHandle.h>
#include <World/Actor.h>
#include <World/SceneComponent.h>
#include <World/World.h>

// 공간 표준 노드의 계산 도우미다(Docs/Design/AiRuntime 8.13절). 쓰는 cpp가 Actor·SceneComponent
// 생성 헤더를 include한다.
namespace rocks::bt_spatial {

// 두 벡터의 XY 사이 각의 cos이다(UE FVector::CosineAngle2D — Z를 0으로 하고 정규화한 내적, 길이
// 0인 쪽이 있으면 0).
inline double CosineAngle2D(const Vec3d& a, const Vec3d& b) noexcept {
    const Vec3d flatA(a.x, a.y, 0.0);
    const Vec3d flatB(b.x, b.y, 0.0);
    const Vec3d unitA = flatA.NormalizedOr(Vec3d::Zero());
    const Vec3d unitB = flatB.NormalizedOr(Vec3d::Zero());
    return Dot(unitA, unitB);
}

// 반각(도)의 cos이다(UE FMath::Cos(FMath::DegreesToRadians(angle))).
inline double HalfAngleDot(double degrees) noexcept {
    return math::Cos(math::DegreesToRadians(degrees));
}

// actor 뿌리의 월드 회전이다(뿌리가 없으면 비었다 — UE GetActorRotation).
inline Optional<Quatd> ActorQuaternion(World& world, ObjectHandle actor) noexcept {
    auto root =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
    if (!root || root.Value().IsNull()) {
        return {};
    }

    auto rotation = world.With<SceneComponent>(
        root.Value(), [](SceneComponent& scene) noexcept { return scene.WorldQuaternion(); });
    return rotation ? Optional<Quatd>(rotation.Value()) : Optional<Quatd>();
}

// actor의 앞 방향이다(UE GetActorForwardVector — 뿌리가 없으면 +X).
inline Vec3d ActorForward(World& world, ObjectHandle actor) noexcept {
    const Optional<Quatd> rotation = ActorQuaternion(world, actor);
    return rotation.HasValue() ? rotation.Value().GetForwardVector() : Vec3d::UnitX();
}

// 살아 있는 Actor의 위치다(Actor가 아니거나 사라졌으면 비었다).
inline Optional<Vec3d> LiveActorLocation(World& world, ObjectHandle actor) noexcept {
    auto location =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.ActorLocation(); });
    return location ? Optional<Vec3d>(location.Value()) : Optional<Vec3d>();
}

} // namespace rocks::bt_spatial
