#pragma once

#include <Gameplay/Components/CharacterMovementComponent.h>
#include <Gameplay/Pawn.h>
#include <Meta/Annotations.h>
#include <Object/Event.h>
#include <Object/SubobjectDefaultsContext.h>
#include <World/Physics/HitResult.h>
#include <World/Primitives/CapsuleComponent.h>

namespace rocks {

// 걷고 뛰는 Pawn이다(UE ACharacter — Docs/Design/EngineRuntime 35.2절, CM13). root는 capsule
// (반지름 34, 반 높이 88, 충돌 profile Pawn — 다른 캐릭터가 밟고 서지 못한다), 이동은
// CharacterMovementComponent다. 점프는 Jump()·StopJumping()으로 누르고 떼며, 이동 컴포넌트가 다음
// 이동에서 처리한다(jumpMaxHoldTime 동안 누르고 있으면 계속 위로 민다, jumpMaxCount번까지 공중
// 점프). control rotation의 yaw를 따른다(useControllerRotationYaw 참 — UE 기본). 조종되기 전(이동
// 모드 None)에는 움직이지 않는다(UE와 같다 — Possess의 Restart가 기본 모드를 정한다).
//
// 사용 예(입력 바인딩):
//   character.AddMovementInput(forward, axis);
//   if (jumpPressed) { character.Jump(); } else { character.StopJumping(); }
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(WorldOnly)
class ROCKS_GAMEPLAY_API Character : public Pawn {
    ROCKS_GENERATED_BODY()

public:
    // UE 생성자 capsule 크기(cm — Character.cpp)다.
    static constexpr float DefaultCapsuleRadius = 34.0f;
    static constexpr float DefaultCapsuleHalfHeight = 88.0f;
    // 웅크린 눈 높이 / 웅크린 반 높이다(UE RecalculateCrouchedEyeHeight EyeHeightRatio —
    // Character.cpp:533–541).
    static constexpr double CrouchedEyeHeightRatio = 0.8;

    explicit Character(Allocator& allocator) noexcept;
    ~Character() noexcept override;

    ObjectHandle CapsuleComponentHandle() const noexcept {
        return capsuleComponent.Handle();
    }

    ObjectHandle CharacterMovementHandle() const noexcept {
        return characterMovement.Handle();
    }

    // 캐릭터 이동의 MovementBase다(UE ACharacter BasedMovement.MovementBase — Pawn 이동 base).
    // 걷는 중 바닥 컴포넌트, 떨어지는 중이거나 캐릭터 이동이 없으면 null이다.
    //
    // 사용 예:
    //   if (character.MovementBaseComponent() == elevator) {
    //       // 승강기 위에 서 있다
    //   }
    ObjectHandle MovementBaseComponent() const noexcept override;

    // capsule 크기·profile·step-up 금지를 정한다(UE ACharacter 생성자 — SpawnActor가 부른다).
    static Result<void> InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept;

    // --- 눈 높이·경로 agent(Docs/Design/EngineRuntime 39.2절) ---

    // 웅크린 눈 높이(cm)다: 이동 컴포넌트의 crouchedHalfHeight × CrouchedEyeHeightRatio(UE
    // CrouchedEyeHeight — 이동 컴포넌트가 없으면 baseEyeHeight). 웅크린 반 높이를 바꾸면 따라간다.
    double CrouchedEyeHeight() const noexcept;

    // 웅크렸으면 CrouchedEyeHeight, 아니면 baseEyeHeight다.
    double EyeHeight() const noexcept override;

    // 이동 컴포넌트의 발 위치, 없으면 capsule 바닥(Actor 위치 − scale 적용 반 높이)이다(UE
    // ACharacter::GetNavAgentLocation — Character.cpp:1337). 둘 다 없으면 Pawn 기본.
    Vec3d NavAgentLocation() const noexcept override;

    // --- 점프(UE ACharacter — Character.cpp) ---

    // 점프 버튼을 눌렀다(UE Jump — 다음 이동에서 처리).
    ROCKS_FUNCTION(ScriptCallable) void Jump() noexcept;
    // 점프 버튼을 뗐다(UE StopJumping — 점프 상태 정리).
    ROCKS_FUNCTION(ScriptCallable) void StopJumping() noexcept;
    // 지금 점프할 수 있는지다(UE CanJump — 웅크림 아님 + 횟수·hold 규칙).
    bool CanJump() const noexcept;
    // 떨어지는 중 첫 점프를 허용하는지다(UE CanJumpWhileFalling — 기본 거짓).
    virtual bool CanJumpWhileFalling() const noexcept {
        return false;
    }

    // 이동 직전 점프 입력을 처리한다(UE CheckJumpInput — 이동 컴포넌트가 부른다).
    void CheckJumpInput(double deltaSeconds) noexcept;
    // 이동 뒤 점프 입력 시간을 센다(UE ClearJumpInput).
    void ClearJumpInput(double deltaSeconds) noexcept;
    // 점프 상태를 비운다(UE ResetJumpState — 떨어지는 중이 아니면 횟수도).
    void ResetJumpState() noexcept;
    // 점프가 위로 미는 중인지다(UE IsJumpProvidingForce).
    bool IsJumpProvidingForce() const noexcept {
        return jumpForceTimeRemaining_ > 0.0;
    }

    double JumpMaxHoldTime() const noexcept {
        return jumpMaxHoldTime_;
    }

    // 오류: 음수·비유한.
    Result<void> SetJumpMaxHoldTime(double seconds) noexcept;

    int32 JumpMaxCount() const noexcept {
        return jumpMaxCount_;
    }

    // 오류: 1 미만.
    Result<void> SetJumpMaxCount(int32 count) noexcept;

    int32 JumpCurrentCount() const noexcept {
        return jumpCurrentCount_;
    }

    int32 JumpCurrentCountPreJump() const noexcept {
        return jumpCurrentCountPreJump_;
    }

    bool IsPressedJump() const noexcept {
        return pressedJump_;
    }

    double JumpForceTimeRemaining() const noexcept {
        return jumpForceTimeRemaining_;
    }

    // 이동 컴포넌트가 점프 힘 시간을 쓴다(UE JumpForceTimeRemaining 직접 쓰기).
    void SetJumpForceTimeRemaining(double seconds) noexcept {
        jumpForceTimeRemaining_ = seconds;
    }

    // 웅크린 상태다(UE bIsCrouched — 35.12절).
    bool IsCrouched() const noexcept {
        return crouched_;
    }

    // 웅크리고 싶다·그만 웅크리고 싶다(UE Crouch·UnCrouch — 다음 이동에서 처리).
    void Crouch() noexcept;
    void UnCrouch() noexcept;
    // 웅크릴 수 있는지다(UE CanCrouch — 웅크리지 않음 + canCrouch + root 시뮬레이션 아님).
    bool CanCrouch() const noexcept;

    // --- root motion(Docs/Design/EngineRuntime 35.16절) ---

    // 애니메이션의 움직임으로 움직이는 재생이 있는지다(UE IsPlayingRootMotion). 일시정지했거나 끝에
    // 머문 재생도 센다.
    bool IsPlayingRootMotion() const noexcept;

    // 애니메이션의 이동에 곱하는 배율이다(UE AnimRootMotionTranslationScale — 기본 1). 회전에는
    // 곱하지 않는다. 저장하지 않는다.
    //
    // 사용 예(목표까지 남은 거리에 맞춰 도약을 늘린다):
    //   (void)character.SetRootMotionTranslationScale(distance / authoredDistance);
    double RootMotionTranslationScale() const noexcept {
        return rootMotionTranslationScale_;
    }

    // 오류: 비유한.
    Result<void> SetRootMotionTranslationScale(double scale) noexcept;

    // 이동 컴포넌트가 있으면 참이다. 이동이 움직임을 가져가 충돌하며 움직인다.
    bool ConsumesRootMotion() const noexcept override;

    // 처음 등록 때 capsule 크기(unscaled cm — UE class default 대신, 35.12절)다.
    float StandingCapsuleRadius() const noexcept {
        return standingCapsuleRadius_;
    }

    float StandingCapsuleHalfHeight() const noexcept {
        return standingCapsuleHalfHeight_;
    }

    // 이동 컴포넌트가 부른다(UE SetIsCrouched·OnStartCrouch·OnEndCrouch·BaseChange·MoveBlockedBy).
    void SetIsCrouched(bool crouched) noexcept {
        crouched_ = crouched;
    }

    void NotifyStartCrouch(double halfHeightAdjust, double scaledHalfHeightAdjust) noexcept;
    void NotifyEndCrouch(double halfHeightAdjust, double scaledHalfHeightAdjust) noexcept;
    void NotifyBaseChanged() noexcept;
    void NotifyMoveBlockedBy(const HitResult& hit) noexcept;

    // 속도를 주고 Falling으로 날린다(UE LaunchCharacter — 덮지 않는 성분은 지금 속도를 더한다).
    ROCKS_FUNCTION(ScriptCallable)
    void LaunchCharacter(const Vec3d& launchVelocity, bool xyOverride, bool zOverride) noexcept;

    // --- 이동 컴포넌트가 부르는 알림(UE ACharacter 함수 — 이벤트를 낸다) ---

    void NotifyLanded(const HitResult& hit) noexcept;
    void NotifyJumpApex() noexcept;
    void NotifyMovementModeChanged(MovementMode previousMode, uint8 previousCustomMode) noexcept;
    void NotifyFalling() noexcept;
    void NotifyWalkingOffLedge(const Vec3d& previousFloorImpactNormal,
                               const Vec3d& previousFloorContactNormal,
                               const Vec3d& previousLocation, double timeDelta) noexcept;

    // --- 이벤트(UE delegate — hook 뒤 발행) ---
    ROCKS_PROPERTY(Category = "Character", Params = "hit") Event<const HitResult&> landed;
    ROCKS_PROPERTY(Category = "Character") Event<> jumped;
    ROCKS_PROPERTY(Category = "Character") Event<> jumpApexReached;
    ROCKS_PROPERTY(Category = "Character", Params = "previousMode,previousCustomMode")
    Event<MovementMode, uint8> movementModeChanged;
    ROCKS_PROPERTY(Params = "halfHeightAdjust,scaledHalfHeightAdjust")
    Event<double, double> crouchStarted;
    ROCKS_PROPERTY(Params = "halfHeightAdjust,scaledHalfHeightAdjust")
    Event<double, double> crouchEnded;

protected:
    // 조종이 시작될 때 점프 상태를 비우고 기본 이동 모드로 둔다(UE ACharacter::Restart). 파생이
    // 재정의하면 Character::OnRestart()를 먼저 부른다.
    void OnRestart() noexcept override;

    // Controller 없이 움직이게 한 캐릭터(runPhysicsWithNoController)는 시작 때 기본 이동 모드로
    // 둔다(UE PostInitializeComponents). 재정의하면 Character::OnStart()를 부른다.
    void OnStart() noexcept override;

    // UE OnLanded·OnJumped·OnMovementModeChanged·Falling·OnWalkingOffLedge·OnLaunched hook이다.
    virtual void OnLanded(const HitResult& hit) noexcept {
        (void)hit;
    }

    virtual void OnJumped() noexcept {
    }

    virtual void OnJumpApex() noexcept {
    }

    virtual void OnMovementModeChanged(MovementMode previousMode,
                                       uint8 previousCustomMode) noexcept {
        (void)previousMode;
        (void)previousCustomMode;
    }

    virtual void OnFalling() noexcept {
    }

    // UE OnStartCrouch·OnEndCrouch(반 높이 변화 — 눈 높이·메시 보정은 CM7)·MoveBlockedBy hook이다.
    virtual void OnStartCrouch(double halfHeightAdjust, double scaledHalfHeightAdjust) noexcept {
        (void)halfHeightAdjust;
        (void)scaledHalfHeightAdjust;
    }

    virtual void OnEndCrouch(double halfHeightAdjust, double scaledHalfHeightAdjust) noexcept {
        (void)halfHeightAdjust;
        (void)scaledHalfHeightAdjust;
    }

    virtual void OnMoveBlockedBy(const HitResult& hit) noexcept {
        (void)hit;
    }

    // 처음 등록 때 capsule 크기를 기억한다.
    Result<void> OnAwake() noexcept override;
    // capsule에 canAffectNavigationGeneration을 전한다(UE ACharacter::UpdateNavigationRelevance —
    // Character.cpp:255–259).
    void UpdateNavigationRelevance() noexcept override;

    virtual void OnWalkingOffLedge(const Vec3d& previousFloorImpactNormal,
                                   const Vec3d& previousFloorContactNormal,
                                   const Vec3d& previousLocation, double timeDelta) noexcept {
        (void)previousFloorImpactNormal;
        (void)previousFloorContactNormal;
        (void)previousLocation;
        (void)timeDelta;
    }

    virtual void OnLaunched(const Vec3d& launchVelocity, bool xyOverride, bool zOverride) noexcept {
        (void)launchVelocity;
        (void)xyOverride;
        (void)zOverride;
    }

    ROCKS_PROPERTY(Subobject, Root) ObjectRef<CapsuleComponent> capsuleComponent;
    ROCKS_PROPERTY(Subobject) ObjectRef<CharacterMovementComponent> characterMovement;

private:
    // UE JumpIsAllowedInternal.
    bool JumpIsAllowedInternal() const noexcept;
    bool MovementIsFalling() const noexcept;
    bool MovementCanAttemptJump() const noexcept;

    ROCKS_PROPERTY(ReadOnly, Name = "jumpMaxHoldTime", Edit, Category = "Character", Min = 0,
                   Units = "Seconds", Help = "Longest time holding jump keeps adding upward speed.")
    double jumpMaxHoldTime_ = 0.0;
    ROCKS_PROPERTY(ReadOnly, Name = "jumpMaxCount", Edit, Category = "Character", Min = 1,
                   Help = "Jumps allowed before landing, counting the first one.")
    int32 jumpMaxCount_ = 1;
    ROCKS_NATIVE() bool pressedJump_ = false;
    ROCKS_NATIVE() bool wasJumping_ = false;
    ROCKS_NATIVE() bool crouched_ = false;
    ROCKS_NATIVE() float standingCapsuleRadius_ = DefaultCapsuleRadius;
    ROCKS_NATIVE() float standingCapsuleHalfHeight_ = DefaultCapsuleHalfHeight;
    ROCKS_NATIVE() double jumpKeyHoldTime_ = 0.0;
    ROCKS_NATIVE() double jumpForceTimeRemaining_ = 0.0;
    ROCKS_NATIVE() int32 jumpCurrentCount_ = 0;
    ROCKS_NATIVE() int32 jumpCurrentCountPreJump_ = 0;
    ROCKS_NATIVE() double rootMotionTranslationScale_ = 1.0;
};

} // namespace rocks
