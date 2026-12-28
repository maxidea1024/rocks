#include "CharacterMovementInternal.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Transform.h>
#include <Gameplay/Character.generated.h>
#include <Gameplay/Components/CharacterMovementComponent.generated.h>
#include <Gameplay/Components/PawnMovementComponent.generated.h>
#include <Gameplay/Pawn.generated.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Movement/MovementComponent.generated.h>
#include <World/Movement/NavMovementComponent.generated.h>
#include <World/Movement/RootMotionModifierContext.h>
#include <World/Movement/RootMotionMove.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>

// CharacterMovementComponent의 애니메이션 root motion이다(Docs/Design/EngineRuntime 35.16절 — UE
// CharacterMovementComponent.cpp TickCharacterPose·ConstrainAnimRootMotionVelocity·
// ApplyRootMotionToVelocity와 PerformMovement의 해당 부분).
namespace rocks {

using character_movement::WithCharacter;

namespace character_movement_root_motion {

// scene의 World 변환이다. 없으면 비어 있다.
Optional<Transform> WorldTransformOf(World& world, ObjectHandle scene) noexcept {
    Optional<Transform> transform;
    (void)world.With<SceneComponent>(scene, [&](const SceneComponent& value) noexcept {
        transform = Transform(value.WorldQuaternion(), value.WorldLocation(), value.WorldScale3D());
    });
    return transform;
}

} // namespace character_movement_root_motion

bool CharacterMovementComponent::IsCharacterPlayingRootMotion() const noexcept {
    return HasWorld() &&
           WithCharacter(GetWorld(), CharacterOwner(), false, [](Character& character) noexcept {
               return character.IsPlayingRootMotion();
           });
}

bool CharacterMovementComponent::PrepareRootMotion(double deltaSeconds) noexcept {
    ROCKS_ASSERT(!hasRootMotion_);
    if (deltaSeconds < MinTickTime) {
        return true;
    }

    World& world = GetWorld();
    const ObjectHandle provider = FindRootMotionProvider(world, CharacterOwner());
    if (provider.IsNull()) {
        return true;
    }

    SetRootMotionProvider(provider);
    // 이벤트 처리기가 재생의 끝에서 배율을 되돌려도 이번 움직임에는 재생하던 값을 쓴다.
    const double translationScale =
        WithCharacter(world, CharacterOwner(), 1.0, [](Character& character) noexcept {
            return character.RootMotionTranslationScale();
        });
    Optional<Transform3f> motion = AdvanceRootMotion(world, provider, deltaSeconds);
    if (!HasValidData()) {
        return false;
    }

    // 처리기가 이동을 멈췄거나 물리에 넘겼으면 움직임을 버린다.
    if (!motion || IsImmobile()) {
        return true;
    }

    RootMotionModifierContext context;
    context.provider = provider;
    context.deltaSeconds = deltaSeconds;
    context.translationScale = translationScale;
    context.up = -gravityDirection_;
    // 걷기는 바닥을 따라가고, 떨어질 때는 중력 방향의 속도를 지킨다.
    context.appliesHeight = !IsMovingOnGround() && !IsFalling();
    motion = ModifyRootMotion(world, CharacterOwner(), context, *motion);
    if (!HasValidData()) {
        return false;
    }

    if (IsImmobile()) {
        return true;
    }

    const Optional<Transform> component =
        character_movement_root_motion::WorldTransformOf(world, provider);
    const Optional<Transform> updated =
        character_movement_root_motion::WorldTransformOf(world, UpdatedComponent());
    if (!component || !updated) {
        return true;
    }

    const RootMotionMove move = ConvertRootMotionToWorld(*component, *updated, *motion);
    hasRootMotion_ = true;
    rootMotionVelocity_ = move.translation * (1.0 / deltaSeconds);
    rootMotionRotation_ = move.rotation;
    ApplyRootMotionToVelocity();
    return true;
}

bool CharacterMovementComponent::IsImmobile() const noexcept {
    return movementMode_ == MovementMode::None || ShouldSkipUpdate() ||
           IsUpdatedSimulatingPhysics();
}

void CharacterMovementComponent::DiscardRootMotion(double deltaSeconds) noexcept {
    if (deltaSeconds < MinTickTime) {
        return;
    }

    World& world = GetWorld();
    const ObjectHandle provider = FindRootMotionProvider(world, CharacterOwner());
    if (!provider.IsNull()) {
        SetRootMotionProvider(provider);
        (void)AdvanceRootMotion(world, provider, deltaSeconds);
    }
}

void CharacterMovementComponent::ApplyRootMotionToVelocity() noexcept {
    if (!hasRootMotion_) {
        return;
    }

    // UE ConstrainAnimRootMotionVelocity: 떨어지는 중에는 중력 방향의 속도를 지킨다.
    Vec3d velocity = rootMotionVelocity_;
    if (IsFalling()) {
        SetGravitySpaceZ(velocity, GravitySpaceZ(velocity_));
    }

    velocity_ = velocity;
}

void CharacterMovementComponent::ApplyRootMotionRotation() noexcept {
    if (hasRootMotion_ && !(rootMotionRotation_ == Quatd::Identity())) {
        (void)MoveUpdatedComponent(Vec3d(), rootMotionRotation_ * UpdatedRotation(), true, nullptr,
                                   TeleportMode::None);
    }
}

Vec3d CharacterMovementComponent::DeflectedVelocity(const Vec3d& newVelocity) const noexcept {
    return hasRootMotion_ ? ProjectToGravityFloor(velocity_) + GravitySpaceComponentZ(newVelocity)
                          : newVelocity;
}

void CharacterMovementComponent::SetRootMotionProvider(ObjectHandle provider) noexcept {
    if (rootMotionProvider_ == provider) {
        return;
    }

    // 갱신 대상의 간선은 기반(MovementComponent)이 걸고 뗀다. 여기서 떼면 안 된다.
    if (HasWorld() && !rootMotionProvider_.IsNull() && rootMotionProvider_ != UpdatedComponent()) {
        (void)GetWorld().RemoveTickPrerequisite({rootMotionProvider_}, {Handle()},
                                                TickEdgeSource::Framework);
    }

    rootMotionProvider_ = provider;
    if (HasWorld() && !provider.IsNull() && provider != UpdatedComponent()) {
        (void)GetWorld().AddTickPrerequisite({provider}, {Handle()}, TickEdgeSource::Framework);
    }
}

} // namespace rocks
