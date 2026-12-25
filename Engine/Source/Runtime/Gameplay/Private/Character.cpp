#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Gameplay/Character.generated.h>
#include <Gameplay/Character.h>
#include <Gameplay/Components/CharacterMovementComponent.generated.h>
#include <Gameplay/Components/CharacterMovementComponent.h>
#include <Gameplay/Pawn.generated.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Movement/RootMotionMove.h>
#include <World/Primitives/CapsuleComponent.generated.h>
#include <World/Primitives/CapsuleComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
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
      movementModeChanged(allocator), crouchStarted(allocator), crouchEnded(allocator) {
    // UE ACharacter 생성자: control rotation의 yaw만 따른다.
    SetUseControllerRotation(false, true, false);
}

Character::~Character() noexcept = default;

ObjectHandle Character::MovementBaseComponent() const noexcept {
    const ObjectHandle movement = CharacterMovementHandle();
    if (movement.IsNull() || !HasWorld()) {
        return {};
    }

    auto base = GetWorld().With<CharacterMovementComponent>(
        movement, [](CharacterMovementComponent& value) noexcept { return value.MovementBase(); });
    return base ? base.Value() : ObjectHandle{};
}

bool Character::IsPlayingRootMotion() const noexcept {
    return HasWorld() && !FindRootMotionProvider(GetWorld(), Handle()).IsNull();
}

Result<void> Character::SetRootMotionTranslationScale(double scale) noexcept {
    if (!math::IsFinite(scale)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    rootMotionTranslationScale_ = scale;
    return Result<void>::Success();
}

bool Character::ConsumesRootMotion() const noexcept {
    return !CharacterMovementHandle().IsNull();
}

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

        // UE Character.cpp:82 — capsule이 물리 볼륨을 추적한다(헤엄 — 35.14절).
        capsule.SetShouldUpdatePhysicsVolume(true);

        return capsule.SetCollisionProfileName(PawnCollisionProfile);
    });
}

Result<void> Character::OnAwake() noexcept {
    // 서 있는 capsule 크기를 기억한다(UE는 class default의 capsule — 35.12절). 편집·저장 값이
    // 들어온 뒤다.
    if (!capsuleComponent.Handle().IsNull() && HasWorld()) {
        (void)GetWorld().With<CapsuleComponent>(
            capsuleComponent.Handle(), [this](CapsuleComponent& capsule) noexcept {
                standingCapsuleRadius_ = capsule.UnscaledCapsuleRadius();
                standingCapsuleHalfHeight_ = capsule.UnscaledCapsuleHalfHeight();
            });
    }

    return Pawn::OnAwake();
}

void Character::UpdateNavigationRelevance() noexcept {
    if (capsuleComponent.Handle().IsNull() || !HasWorld()) {
        return;
    }

    const bool affect = CanAffectNavigationGeneration();
    (void)GetWorld().With<CapsuleComponent>(capsuleComponent.Handle(),
                                            [affect](CapsuleComponent& capsule) noexcept {
                                                capsule.SetCanEverAffectNavigation(affect);
                                            });
}

double Character::CrouchedEyeHeight() const noexcept {
    if (characterMovement.Handle().IsNull() || !HasWorld()) {
        return static_cast<double>(BaseEyeHeight());
    }

    auto height = GetWorld().With<CharacterMovementComponent>(
        characterMovement.Handle(), [](CharacterMovementComponent& movement) noexcept {
            return movement.Settings().crouchedHalfHeight * CrouchedEyeHeightRatio;
        });
    return height ? height.Value() : static_cast<double>(BaseEyeHeight());
}

double Character::EyeHeight() const noexcept {
    return IsCrouched() ? CrouchedEyeHeight() : Pawn::EyeHeight();
}

Vec3d Character::NavAgentLocation() const noexcept {
    // UE GetNavAgentLocation(Character.cpp:1337).
    if (!HasWorld()) {
        return Pawn::NavAgentLocation();
    }

    World& world = GetWorld();
    if (!characterMovement.Handle().IsNull()) {
        auto feet = world.With<CharacterMovementComponent>(
            characterMovement.Handle(),
            [](CharacterMovementComponent& movement) noexcept { return movement.FeetLocation(); });
        if (feet && feet.Value().HasValue()) {
            return feet.Value().Value();
        }
    }

    if (!capsuleComponent.Handle().IsNull()) {
        auto bottom = world.With<CapsuleComponent>(
            capsuleComponent.Handle(), [](CapsuleComponent& capsule) noexcept {
                return static_cast<double>(capsule.ScaledCapsuleHalfHeight());
            });
        if (bottom) {
            return ActorLocation() - Vec3d(0.0, 0.0, bottom.Value());
        }
    }

    return Pawn::NavAgentLocation();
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

// --- 웅크림(UE ACharacter Crouch·UnCrouch·CanCrouch) ---

void Character::Crouch() noexcept {
    // 다음 이동에서 웅크린다(UE Crouch — bWantsToCrouch).
    if (characterMovement.Handle().IsNull() || !HasWorld()) {
        return;
    }

    const bool can = CanCrouch();
    (void)GetWorld().With<CharacterMovementComponent>(
        characterMovement.Handle(), [can](CharacterMovementComponent& movement) noexcept {
            if (can) {
                movement.SetWantsToCrouch(true);
            } else if (!movement.CanEverCrouch()) {
                Log::Debug(LogGameplay,
                           "Character is trying to crouch, but crouching is disabled (canCrouch)");
            }
        });
}

void Character::UnCrouch() noexcept {
    if (characterMovement.Handle().IsNull() || !HasWorld()) {
        return;
    }

    (void)GetWorld().With<CharacterMovementComponent>(
        characterMovement.Handle(),
        [](CharacterMovementComponent& movement) noexcept { movement.SetWantsToCrouch(false); });
}

bool Character::CanCrouch() const noexcept {
    // UE CanCrouch: 웅크리지 않음, 웅크릴 수 있는 이동, root가 시뮬레이션하지 않음.
    if (IsCrouched() || characterMovement.Handle().IsNull() || !HasWorld()) {
        return false;
    }

    World& world = GetWorld();
    auto ever = world.With<CharacterMovementComponent>(
        characterMovement.Handle(),
        [](CharacterMovementComponent& movement) noexcept { return movement.CanEverCrouch(); });
    if (!ever || !ever.Value()) {
        return false;
    }

    const ObjectHandle root = RootComponent();
    if (root.IsNull()) {
        return false;
    }

    auto simulating =
        world.With<PrimitiveComponent>(root, [](PrimitiveComponent& primitive) noexcept {
            return primitive.IsSimulatingPhysics();
        });
    return !(simulating && simulating.Value());
}

void Character::NotifyStartCrouch(double halfHeightAdjust, double scaledHalfHeightAdjust) noexcept {
    // UE OnStartCrouch(눈 높이·메시 보정은 CM7) → 이벤트.
    OnStartCrouch(halfHeightAdjust, scaledHalfHeightAdjust);
    if (HasWorld()) {
        World& world = GetWorld();
        crouchStarted.Broadcast({world.Objects(), world.Access(), Handle()}, halfHeightAdjust,
                                scaledHalfHeightAdjust);
    }
}

void Character::NotifyEndCrouch(double halfHeightAdjust, double scaledHalfHeightAdjust) noexcept {
    OnEndCrouch(halfHeightAdjust, scaledHalfHeightAdjust);
    if (HasWorld()) {
        World& world = GetWorld();
        crouchEnded.Broadcast({world.Objects(), world.Access(), Handle()}, halfHeightAdjust,
                              scaledHalfHeightAdjust);
    }
}

void Character::NotifyBaseChanged() noexcept {
    // UE BaseChange: 새 base의 Actor가 밟기를 거절하면 뛰어내린다.
    if (characterMovement.Handle().IsNull() || !HasWorld()) {
        return;
    }

    World& world = GetWorld();
    ObjectHandle base;
    bool moving = false;
    (void)world.With<CharacterMovementComponent>(
        characterMovement.Handle(), [&](CharacterMovementComponent& movement) noexcept {
            base = movement.MovementBase();
            moving = movement.GetMovementMode() != MovementMode::None;
        });
    if (!moving || base.IsNull()) {
        return;
    }

    auto baseOwner = world.With<SceneComponent>(
        base, [](SceneComponent& scene) noexcept { return scene.GetOwner(); });
    if (!baseOwner || baseOwner.Value().IsNull()) {
        return;
    }

    const ObjectHandle self = Handle();
    auto accepts = world.With<Actor>(baseOwner.Value(), [self](Actor& actor) noexcept {
        return actor.CanBeBaseForCharacter(self);
    });
    if (accepts && !accepts.Value()) {
        const ObjectHandle baseActor = baseOwner.Value();
        (void)world.With<CharacterMovementComponent>(
            characterMovement.Handle(), [baseActor](CharacterMovementComponent& movement) noexcept {
                movement.JumpOff(baseActor);
            });
    }
}

void Character::NotifyMoveBlockedBy(const HitResult& hit) noexcept {
    OnMoveBlockedBy(hit);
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
    // UE Restart: 점프 상태를 비우고, 웅크림을 풀고, 기본 이동 모드로 둔다.
    jumpCurrentCount_ = 0;
    jumpCurrentCountPreJump_ = 0;
    pressedJump_ = false;
    ResetJumpState();
    UnCrouch();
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
