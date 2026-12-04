#include <Core/Math/MathUtility.h>
#include <Gameplay/Character.generated.h>
#include <Gameplay/Character.h>
#include <Gameplay/Components/CharacterMovementComponent.generated.h>
#include <Gameplay/Components/CharacterMovementComponent.h>
#include <Gameplay/Pawn.generated.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Primitives/CapsuleComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

// Character다(UE ACharacter — Docs/Design/EngineRuntime 35.2절, CM13).
namespace rocks {

namespace {

// UE 기본 Pawn 충돌 profile 이름(UCollisionProfile::Pawn_ProfileName)이다.
constexpr const char* PawnCollisionProfile = "Pawn";

} // namespace

Character::Character(Allocator& allocator) noexcept
    : Pawn(allocator), landed(allocator), jumped(allocator), jumpApexReached(allocator),
      movementModeChanged(allocator) {
    // UE ACharacter 생성자: control rotation의 yaw만 따른다.
    SetUseControllerRotation(false, true, false);
}

Character::~Character() noexcept = default;

Result<void> Character::InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept {
    // UE 생성자: capsule 34 × 88, Pawn profile, 다른 캐릭터가 밟고 서지 못함.
    return context.With(&Character::capsuleComponent, [](CapsuleComponent& capsule) noexcept {
        if (auto sized = capsule.SetCapsuleSize(DefaultCapsuleRadius, DefaultCapsuleHalfHeight);
            !sized) {
            return sized;
        }

        if (auto stepped = capsule.SetCanCharacterStepUpOn(CanBeCharacterBase::No); !stepped) {
            return stepped;
        }

        return capsule.SetCollisionProfileName(PawnCollisionProfile);
    });
}

Result<void> Character::SetJumpMaxHoldTime(double seconds) noexcept {
    if (!math::IsFinite(seconds) || seconds < 0.0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    jumpMaxHoldTime_ = seconds;
    return Result<void>::Success();
}

Result<void> Character::SetJumpMaxCount(int32 count) noexcept {
    if (count < 1) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    jumpMaxCount_ = count;
    return Result<void>::Success();
}

bool Character::MovementIsFalling() const noexcept {
    if (characterMovement.Handle().IsNull() || !HasWorld()) {
        return false;
    }

    auto falling = GetWorld().With<CharacterMovementComponent>(
        characterMovement.Handle(),
        [](CharacterMovementComponent& movement) noexcept { return movement.IsFalling(); });
    return falling && falling.Value();
}

bool Character::MovementCanAttemptJump() const noexcept {
    if (characterMovement.Handle().IsNull() || !HasWorld()) {
        return false;
    }

    auto can = GetWorld().With<CharacterMovementComponent>(
        characterMovement.Handle(),
        [](CharacterMovementComponent& movement) noexcept { return movement.CanAttemptJump(); });
    return can && can.Value();
}

void Character::Jump() noexcept {
    // UE Jump.
    pressedJump_ = true;
    jumpKeyHoldTime_ = 0.0;
}

void Character::StopJumping() noexcept {
    // UE StopJumping.
    pressedJump_ = false;
    ResetJumpState();
}

bool Character::CanJump() const noexcept {
    // UE CanJumpInternal_Implementation.
    return !IsCrouched() && JumpIsAllowedInternal();
}

bool Character::JumpIsAllowedInternal() const noexcept {
    // UE JumpIsAllowedInternal(Character.cpp).
    bool allowed = MovementCanAttemptJump();
    if (!allowed) {
        return false;
    }

    if (!wasJumping_ || jumpMaxHoldTime_ <= 0.0) {
        if (jumpCurrentCount_ == 0 && MovementIsFalling() && !CanJumpWhileFalling()) {
            allowed = jumpCurrentCount_ + 1 < jumpMaxCount_;
        } else {
            allowed = jumpCurrentCount_ < jumpMaxCount_;
        }
    } else {
        // 누르고 있는 동안 계속 민다.
        const bool keyHeld = pressedJump_ && jumpKeyHoldTime_ < jumpMaxHoldTime_;
        allowed = keyHeld && ((jumpCurrentCount_ < jumpMaxCount_) ||
                              (wasJumping_ && jumpCurrentCount_ == jumpMaxCount_));
    }

    return allowed;
}

void Character::CheckJumpInput(double deltaSeconds) noexcept {
    // UE CheckJumpInput.
    jumpCurrentCountPreJump_ = jumpCurrentCount_;
    if (characterMovement.Handle().IsNull() || !pressedJump_) {
        return;
    }

    // 떨어지는 중 첫 점프는 바닥 점프 한 번을 쓴 것으로 센다.
    const bool firstJump = jumpCurrentCount_ == 0;
    if (firstJump && MovementIsFalling() && !CanJumpWhileFalling()) {
        ++jumpCurrentCount_;
    }

    bool didJump = false;
    if (CanJump()) {
        auto result = GetWorld().With<CharacterMovementComponent>(
            characterMovement.Handle(),
            [deltaSeconds](CharacterMovementComponent& movement) noexcept {
                return movement.DoJump(deltaSeconds);
            });
        didJump = result && result.Value();
    }

    if (didJump && !wasJumping_) {
        ++jumpCurrentCount_;
        jumpForceTimeRemaining_ = jumpMaxHoldTime_;
        OnJumped();
        if (HasWorld()) {
            World& world = GetWorld();
            jumped.Broadcast({world.Objects(), world.Access(), Handle()});
        }
    }

    wasJumping_ = didJump;
}

void Character::ClearJumpInput(double deltaSeconds) noexcept {
    // UE ClearJumpInput.
    if (pressedJump_) {
        jumpKeyHoldTime_ += deltaSeconds;
        if (jumpKeyHoldTime_ >= jumpMaxHoldTime_) {
            pressedJump_ = false;
        }
    } else {
        jumpForceTimeRemaining_ = 0.0;
        wasJumping_ = false;
    }
}

void Character::ResetJumpState() noexcept {
    // UE ResetJumpState.
    pressedJump_ = false;
    wasJumping_ = false;
    jumpKeyHoldTime_ = 0.0;
    jumpForceTimeRemaining_ = 0.0;
    // 이동 컴포넌트가 없으면 횟수를 둔다(UE CharacterMovement && !IsFalling()).
    if (!characterMovement.Handle().IsNull() && !MovementIsFalling()) {
        jumpCurrentCount_ = 0;
        jumpCurrentCountPreJump_ = 0;
    }
}

void Character::LaunchCharacter(const Vec3d& launchVelocity, bool xyOverride,
                                bool zOverride) noexcept {
    // UE LaunchCharacter: 덮지 않는 성분은 지금 속도를 더한다(축은 월드 XY·Z — UE와 같다).
    if (characterMovement.Handle().IsNull() || !HasWorld()) {
        return;
    }

    // UE GetVelocity: root 컴포넌트 속도다.
    Vec3d velocity;
    if (!RootComponent().IsNull()) {
        auto rootVelocity =
            GetWorld().With<SceneComponent>(RootComponent(), [](SceneComponent& scene) noexcept {
                return scene.ComponentVelocity();
            });
        velocity = rootVelocity ? rootVelocity.Value() : Vec3d();
    }

    auto launched = GetWorld().With<CharacterMovementComponent>(
        characterMovement.Handle(), [&](CharacterMovementComponent& movement) noexcept {
            Vec3d finalVelocity = launchVelocity;
            if (!xyOverride) {
                finalVelocity.x += velocity.x;
                finalVelocity.y += velocity.y;
            }

            if (!zOverride) {
                finalVelocity.z += velocity.z;
            }

            movement.Launch(finalVelocity);
        });
    if (launched) {
        OnLaunched(launchVelocity, xyOverride, zOverride);
    }
}

void Character::NotifyLanded(const HitResult& hit) noexcept {
    // UE Landed: OnLanded → LandedDelegate.
    OnLanded(hit);
    if (HasWorld()) {
        World& world = GetWorld();
        landed.Broadcast({world.Objects(), world.Access(), Handle()}, hit);
    }
}

void Character::NotifyJumpApex() noexcept {
    // UE NotifyJumpApex → OnReachedJumpApex.
    OnJumpApex();
    if (HasWorld()) {
        World& world = GetWorld();
        jumpApexReached.Broadcast({world.Objects(), world.Access(), Handle()});
    }
}

void Character::NotifyMovementModeChanged(MovementMode previousMode,
                                          uint8 previousCustomMode) noexcept {
    // UE OnMovementModeChanged: 점프 중 Falling이 아니면 점프 상태를 비운다.
    if (!pressedJump_ || !MovementIsFalling()) {
        ResetJumpState();
    }

    OnMovementModeChanged(previousMode, previousCustomMode);
    if (HasWorld()) {
        World& world = GetWorld();
        movementModeChanged.Broadcast({world.Objects(), world.Access(), Handle()}, previousMode,
                                      previousCustomMode);
    }
}

void Character::OnRestart() noexcept {
    // UE Restart: 점프 상태를 비우고 기본 이동 모드로 둔다(웅크림 해제는 CM13b).
    jumpCurrentCount_ = 0;
    jumpCurrentCountPreJump_ = 0;
    pressedJump_ = false;
    ResetJumpState();
    if (!characterMovement.Handle().IsNull() && HasWorld()) {
        (void)GetWorld().With<CharacterMovementComponent>(
            characterMovement.Handle(), [](CharacterMovementComponent& movement) noexcept {
                movement.SetDefaultMovementMode();
            });
    }
}

void Character::OnStart() noexcept {
    // UE PostInitializeComponents: Controller가 없고 runPhysicsWithNoController면 기본 이동 모드로
    // 둔다(조종되면 Restart가 정한다).
    Pawn::OnStart();
    if (!ControllerHandle().IsNull() || characterMovement.Handle().IsNull() || !HasWorld()) {
        return;
    }

    (void)GetWorld().With<CharacterMovementComponent>(
        characterMovement.Handle(), [](CharacterMovementComponent& movement) noexcept {
            if (movement.Settings().runPhysicsWithNoController) {
                movement.SetDefaultMovementMode();
            }
        });
}

void Character::NotifyFalling() noexcept {
    OnFalling();
}

void Character::NotifyWalkingOffLedge(const Vec3d& previousFloorImpactNormal,
                                      const Vec3d& previousFloorContactNormal,
                                      const Vec3d& previousLocation, double timeDelta) noexcept {
    OnWalkingOffLedge(previousFloorImpactNormal, previousFloorContactNormal, previousLocation,
                      timeDelta);
}

} // namespace rocks
