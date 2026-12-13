#pragma once

#include <Core/Math/Rotator.h>
#include <Gameplay/GameplayTypes.h>
#include <Meta/Annotations.h>
#include <World/Actor.h>

namespace rocks {

// Controller 상태다(UE NAME_Inactive·Playing·Spectating, Docs/Design/EngineRuntime 20.3절).
enum class ControllerState : uint8 {
    // Pawn을 잃었다(파괴 등). PlayerState는 남는다.
    Inactive,
    Playing,
    // 아직 Pawn이 없다(PlayerController 시작 상태).
    Spectating
};

ROCKS_GAMEPLAY_API const char* ControllerStateName(ControllerState state) noexcept;

// Pawn을 조종하는 Actor다(UE AController, 20.3절). 배치하지 않는다. Possess로 Pawn을 얻고
// UnPossess·Pawn 파괴로 잃는다. wantsPlayerState면 OnFrameworkPostAwake에서 PlayerState를 만들고
// 파괴될 때 함께 없앤다. GameDirector가 있으면 파괴될 때 Logout을 부른다(EndPlay 전).
//
// 사용 예:
//   auto possessed = world.With<Controller>(controller, [pawn](Controller& value) noexcept {
//       return value.Possess(pawn);
//   });
//
// 스레드: World의 게임 스레드 전용이다. 객체 포인터는 World::With 범위에서만 쓴다.
// 레벨에 직접 놓지 않는다(NotPlaceable — UE AController notplaceable, 배치 목록에서 빠진다).
ROCKS_CLASS(WorldOnly, NotPlaceable)
class ROCKS_GAMEPLAY_API Controller : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit Controller(Allocator& allocator) noexcept;
    ~Controller() noexcept override;

    ObjectHandle PawnHandle() const noexcept {
        return pawn_;
    }

    ObjectHandle PlayerStateHandle() const noexcept {
        return playerState_;
    }

    ControllerState State() const noexcept {
        return state_;
    }

    // 바라보는 회전이다(도, UE ControlRotation). Pawn이 GetControlRotation으로 읽는다.
    const Rotator<double>& ControlRotation() const noexcept {
        return controlRotation_;
    }

    // 조종 Pawn이 돌고 싶은 회전이다(UE GetDesiredRotation — 기본은 control rotation). 캐릭터
    // 이동의 useControllerDesiredRotation이 쓴다(Docs/Design/EngineRuntime 35.5절).
    virtual Rotator<double> DesiredRotation() const noexcept {
        return controlRotation_;
    }

    // control rotation을 바꾼다(UE SetControlRotation — AiController는 같은 값 건너뛰기·비유한
    // 거부·절대 회전 뿌리 갱신으로 재정의한다).
    virtual void SetControlRotation(const Rotator<double>& rotation) noexcept {
        controlRotation_ = rotation;
    }

    // --- 이동 입력 무시·판정(Docs/Design/EngineRuntime 34.6절 — UE Controller.cpp:90–188) ---

    // 이동 입력 무시를 센다(UE SetIgnoreMoveInput): 참이면 +1(MaxIgnoreMoveInput 255에서 멈춘다 —
    // UE uint8은 넘쳐 0이 된다), 거짓이면 −1(0 아래로 가지 않는다). PlayerController는 Possess할 때
    // 0으로 되돌린다(UE ClientRestart의 ResetIgnoreInputFlags).
    void SetIgnoreMoveInput(bool ignore) noexcept {
        if (ignore) {
            ignoreMoveInput_ =
                ignoreMoveInput_ < MaxIgnoreMoveInput ? ignoreMoveInput_ + 1 : ignoreMoveInput_;
        } else if (ignoreMoveInput_ > 0) {
            --ignoreMoveInput_;
        }
    }

    void ResetIgnoreMoveInput() noexcept {
        ignoreMoveInput_ = 0;
    }

    // 무시 수가 0보다 크다(UE IsMoveInputIgnored).
    virtual bool IsMoveInputIgnored() const noexcept {
        return ignoreMoveInput_ > 0;
    }

    // 시점 입력 무시를 센다(UE SetIgnoreLookInput — Docs/Design/EngineRuntime 37.5절, 이동 입력
    // 무시와 같은 셈). PlayerController는 Possess할 때 0으로 되돌린다.
    void SetIgnoreLookInput(bool ignore) noexcept {
        if (ignore) {
            ignoreLookInput_ =
                ignoreLookInput_ < MaxIgnoreLookInput ? ignoreLookInput_ + 1 : ignoreLookInput_;
        } else if (ignoreLookInput_ > 0) {
            --ignoreLookInput_;
        }
    }

    void ResetIgnoreLookInput() noexcept {
        ignoreLookInput_ = 0;
    }

    // 시점 입력 무시 수가 0보다 크다(UE IsLookInputIgnored).
    virtual bool IsLookInputIgnored() const noexcept {
        return ignoreLookInput_ > 0;
    }

    // 이 프로세스가 조종하는지다(UE IsLocalController — 네트워크 단계 전에는 늘 참, ERD86).
    virtual bool IsLocalController() const noexcept {
        return true;
    }

    // PlayerController인지다(UE IsPlayerController — PlayerController가 참으로 재정의).
    virtual bool IsPlayerController() const noexcept {
        return false;
    }

    // UE IsLocalPlayerController(Controller.h:420 inline).
    bool IsLocalPlayerController() const noexcept {
        return IsPlayerController() && IsLocalController();
    }

    // 경로를 따라가는 중인지다(UE IsFollowingAPath — 기본 거짓, AiController는 경로 추종 상태).
    virtual bool IsFollowingAPath() const noexcept {
        return false;
    }

    // 진행 중 이동을 멈춘다(UE AController::StopMovement — 기본은 아무것도 하지 않는다,
    // AiController는 경로 추종을 끝낸다).
    virtual void StopMovement() noexcept {
    }

    // pawn을 조종한다(UE Possess): OnPossess → Pawn이 바뀌었으면 OnPossessedPawnChanged. 오류:
    // 권한이 없으면(Client World) InvalidArgument, pawn이 이 World의 살아 있는 Pawn이 아니면
    // InvalidArgument(없는 handle은 StaleHandle).
    Result<void> Possess(ObjectHandle pawn) noexcept;

    // 조종을 그만둔다(UE UnPossess): Pawn이 없으면 아무것도 하지 않는다. Pawn이 바뀌었으면
    // OnPossessedPawnChanged.
    void UnPossess() noexcept;

    // Pawn이 파괴될 때 Pawn이 부른다(UE PawnPendingDestroy): UnPossess → Inactive → PlayerState가
    // 없으면 자신도 파괴한다.
    void PawnPendingDestroy(ObjectHandle pawn) noexcept;

protected:
    // Possess 본문이다(UE OnPossess): 기존 Pawn UnPossess → 대상의 기존 Controller UnPossess →
    // pawn.PossessedBy → SetPawn(Tick 간선) → controlRotation = Pawn 회전 → pawn.Restart. 재정의는
    // Controller::OnPossess를 불러야 한다.
    virtual Result<void> OnPossess(ObjectHandle pawn) noexcept;

    // UnPossess 본문이다(UE OnUnPossess): pawn.UnPossessed → SetPawn(null). 재정의는
    // Controller::OnUnPossess를 불러야 한다.
    virtual void OnUnPossess() noexcept;

    // 조종 Pawn이 바뀌었다(UE OnNewPawn 알림 — Controller.cpp:349·403): Possess·UnPossess가 Pawn이
    // 바뀌었을 때 OnPossessedPawnChanged 앞에 부른다. pawn은 새 Pawn(없으면 null)이다.
    virtual void OnNewPawn(ObjectHandle pawn) noexcept {
        (void)pawn;
    }

    // 사용자 hook: 조종하는 Pawn이 바뀌었다.
    virtual void OnPossessedPawnChanged(ObjectHandle, ObjectHandle) noexcept {
    }

    // Pawn의 이동 컴포넌트 OnTick을 이 Controller OnTick 뒤로 하고, 이동 컴포넌트가 Tick하지 않거나
    // 소유 Pawn보다 먼저 Tick하지 않으면 Pawn OnTick도 뒤로 한다(UE AddPawnTickDependency —
    // Controller.cpp:495–517, Docs/Design/EngineRuntime 39.2절 ERD127). SetPawn이 부른다.
    virtual void AddPawnTickDependency(ObjectHandle pawn) noexcept;
    // 두 간선을 뗀다(UE RemovePawnTickDependency).
    virtual void RemovePawnTickDependency(ObjectHandle pawn) noexcept;

    // PlayerState 생성(wantsPlayerState) → GameplayWorldSubsystem 등록.
    // PlayerController·AiController가 이어 쓰고 닫는다.
    Result<void> OnFrameworkPostAwake() noexcept override;
    // Logout(Director가 있으면) → PlayerState 파괴 → UnPossess(Pawn은 남는다) → 등록 해제.
    void OnFrameworkEndPlay(EndPlayReason reason) noexcept override;

    void SetState(ControllerState state) noexcept {
        state_ = state;
    }

    // PlayerState를 만들지다(PlayerController는 참, AiController 기본은 거짓).
    ROCKS_NATIVE() bool wantsPlayerState = false;

private:
    // Pawn을 바꾸고 Tick 간선을 옮긴다(UE SetPawn).
    void SetPawn(ObjectHandle pawn) noexcept;

    ROCKS_NATIVE() ObjectHandle pawn_;
    ROCKS_NATIVE() ObjectHandle playerState_;
    ROCKS_NATIVE() Rotator<double> controlRotation_;
    ROCKS_NATIVE() ControllerState state_ = ControllerState::Spectating;
    // 이동 입력 무시 수다(UE IgnoreMoveInput — uint8, 영속하지 않음).
    static constexpr uint8 MaxIgnoreMoveInput = 255;
    ROCKS_NATIVE() uint8 ignoreMoveInput_ = 0;
    // 시점 입력 무시 수다(UE IgnoreLookInput — uint8, 영속하지 않음).
    static constexpr uint8 MaxIgnoreLookInput = 255;
    ROCKS_NATIVE() uint8 ignoreLookInput_ = 0;
};

} // namespace rocks
