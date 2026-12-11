#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <Gameplay/Ai/AiFocusPriority.h>
#include <Gameplay/Ai/AiRequestId.h>
#include <Gameplay/Ai/PathFollowingComponent.h>
#include <Gameplay/Ai/PathFollowingResult.h>
#include <Gameplay/Ai/PathFollowingTypes.h>
#include <Gameplay/Controller.h>
#include <Meta/Annotations.h>
#include <Object/Event.h>

namespace rocks {

// AI가 조종하는 Controller다(UE AAIController — Docs/Design/EngineRuntime 20.7·39.3절). 기본은
// PlayerState를 만들지 않는다(파생 생성자에서 wantsPlayerState를 켤 수 있다). 경로 추종
// 컴포넌트(pathFollowing)를 subobject로 가지고, 판단 컴포넌트(BrainComponent)가 있으면 Possess·
// UnPossess 때 시작·정리한다. 매 Tick focus(우선순위 칸 — 높은 칸 먼저)를 바라보게 control
// rotation을 정하고 Pawn을 돌린다(Pawn의 useControllerRotation* 규칙 — FaceRotation).
//
// 사용 예:
//   world.With<AiController>(ai, [&](AiController& value) noexcept {
//       (void)value.SetFocus(target);                // Gameplay 칸
//       value.StopMovement();                        // 진행 중 이동을 끝낸다
//   });
//
// 스레드: World의 게임 스레드 전용이다. 객체 포인터는 World::With 범위에서만 쓴다.
ROCKS_CLASS(WorldOnly)
class ROCKS_GAMEPLAY_API AiController : public Controller {
    ROCKS_GENERATED_BODY()

public:
    // control rotation·Pawn 회전 비교 허용 오차(도)다(UE Equals(…, 1e-3f) — AIC:435·475).
    static constexpr double RotationTolerance = 1.0e-3;

    explicit AiController(Allocator& allocator) noexcept;
    ~AiController() noexcept override;

    // --- focus(UE AIC:174–298) ---

    // priority 칸을 비우고 위치를 둔다(UE SetFocalPoint). 오류: 비유한 점은 InvalidArgument(칸은
    // 그대로).
    Result<void> SetFocalPoint(const Vec3d& point,
                               uint8 priority = AiFocusPriority::Gameplay) noexcept;
    // priority 칸을 비우고 actor가 있으면 둔다(UE SetFocus — 약한 참조, 파괴되면 없는 것으로 본다).
    // 오류: 칸 배열을 늘리지 못하면 OutOfMemory.
    Result<void> SetFocus(ObjectHandle actor, uint8 priority = AiFocusPriority::Gameplay) noexcept;
    // priority 칸의 actor·위치를 비운다(UE ClearFocus).
    void ClearFocus(uint8 priority) noexcept;

    // 높은 칸부터 살아 있는 actor가 있으면 FocalPointOnActor(actor), 아니면 위치가 있으면 그
    // 값이다(UE GetFocalPoint). 없으면 비었다.
    Optional<Vec3d> FocalPoint() const noexcept;
    // 그 칸 하나의 값이다(UE GetFocalPointForPriority).
    Optional<Vec3d> FocalPointForPriority(uint8 priority) const noexcept;
    // 높은 칸부터 살아 있는 actor다. 위치 칸을 먼저 만나면 null이다(UE GetFocusActor).
    ObjectHandle FocusActor() const noexcept;
    // 그 칸의 살아 있는 actor다(UE GetFocusActorForPriority).
    ObjectHandle FocusActorForPriority(uint8 priority) const noexcept;

    // actor를 바라볼 점이다(UE GetFocalPointOnActor — 기본은 Actor 위치, 살아 있지 않으면 비었다).
    virtual Optional<Vec3d> FocalPointOnActor(ObjectHandle actor) const noexcept;

    // --- control rotation(UE AIC:426–481) ---

    // Pawn이 있으면 control rotation을 정한다: focus 점이 있으면 (점 − Pawn 눈 위치)의 회전, 없고
    // setControlRotationFromPawnOrientation이면 Pawn 회전. focus Actor가 Pawn이 아니면 pitch 0.
    // updatePawn이고 Pawn 회전이 다르면 Pawn::FaceRotation(UE UpdateControlRotation).
    virtual void UpdateControlRotation(double deltaSeconds, bool updatePawn = true) noexcept;

    // 비유한이면 Warning 뒤 무시한다. 허용 오차 안에서 같지 않을 때만 바꾸고,
    // skipRootComponentUpdate가 거짓이고 뿌리가 absoluteRotation이면 뿌리 월드 회전도 바꾼다(UE
    // AAIController::SetControlRotation).
    void SetControlRotation(const Rotator<double>& rotation) noexcept override;

    // --- 설정(UE AIC:40–56) ---

    bool StartsAiLogicOnPossess() const noexcept {
        return startAiLogicOnPossess_;
    }

    void SetStartAiLogicOnPossess(bool start) noexcept {
        startAiLogicOnPossess_ = start;
    }

    bool StopsAiLogicOnUnpossess() const noexcept {
        return stopAiLogicOnUnpossess_;
    }

    void SetStopAiLogicOnUnpossess(bool stop) noexcept {
        stopAiLogicOnUnpossess_ = stop;
    }

    // 이동 중 focus를 목표 Actor에 두는지다(UE bAllowStrafe — MoveTo가 요청 값으로 바꾼다).
    bool AllowsStrafe() const noexcept {
        return allowStrafe_;
    }

    void SetAllowStrafe(bool allow) noexcept {
        allowStrafe_ = allow;
    }

    bool SetsControlRotationFromPawnOrientation() const noexcept {
        return setControlRotationFromPawnOrientation_;
    }

    void SetControlRotationFromPawnOrientation(bool fromPawn) noexcept {
        setControlRotationFromPawnOrientation_ = fromPawn;
    }

    bool SkipsRootComponentUpdate() const noexcept {
        return skipRootComponentUpdate_;
    }

    void SetSkipRootComponentUpdate(bool skip) noexcept {
        skipRootComponentUpdate_ = skip;
    }

    // --- brain(UE BrainComponent) ---

    // 판단 컴포넌트다(없으면 null). OnFrameworkPostAwake에서 비었으면 소유 Component 중 첫
    // BrainComponent를 쓴다(UE FindComponentByClass).
    ObjectHandle Brain() const noexcept {
        return brain_;
    }

    // 오류: null이 아니고 이 Controller가 가진 BrainComponent가 아니면 InvalidArgument.
    Result<void> SetBrain(ObjectHandle brain) noexcept;

    // --- 이동(UE AIC:797–972) ---

    ObjectHandle PathFollowingHandle() const noexcept {
        return pathFollowing.Handle();
    }

    // 진행 중 이동을 MovementStop | ForcedScript로 끝낸다(UE StopMovement — AIC:817).
    void StopMovement() noexcept override;
    // 경로 추종 상태가 Idle이 아닌지다(UE IsFollowingAPath — AIC:962).
    bool IsFollowingAPath() const noexcept override;
    // 경로 추종 상태다(경로 추종이 없으면 Idle).
    PathFollowingStatus MoveStatus() const noexcept;
    // 지금 이동 요청 id다(없으면 Invalid).
    AiRequestId CurrentMoveRequestId() const noexcept;
    // id가 지금 요청이면 멈추고(속도 0) 참이다(UE PauseMove — AIC:797).
    bool PauseMove(AiRequestId id = AiRequestId::Current()) noexcept;
    // id가 지금 요청이면 잇고 참이다(UE ResumeMove — AIC:807, 경로 밖이면 OffPath로 끝난다).
    bool ResumeMove(AiRequestId id = AiRequestId::Current()) noexcept;
    // 지금 경로가 부분 경로인지다(UE HasPartialPath).
    bool HasPartialPath() const noexcept;
    // 지금 구간 목적지다(UE GetImmediateMoveDestination — 이동 중이 아니면 비었다).
    Optional<Vec3d> ImmediateMoveDestination() const noexcept;
    // 이동 막힘 감지를 켜고 끈다(UE SetMoveBlockDetection).
    void SetMoveBlockDetection(bool enable) noexcept;

    // 이동 요청이 끝났다(UE ReceiveMoveCompleted — OnMoveCompleted hook 앞).
    ROCKS_PROPERTY(Category = "AI", Params = "requestId,result")
    Event<AiRequestId, PathFollowingResultCode> moveCompleted;

    ROCKS_PROPERTY(Subobject) ObjectRef<PathFollowingComponent> pathFollowing;

protected:
    // 사용자 hook: OnTick에서 control rotation 갱신 앞에 부른다(UE Tick의 Super 몫).
    virtual void OnControllerTick(const TickContext& context) noexcept {
        (void)context;
    }

    // 사용자 hook: 이동 요청이 끝났다(UE OnMoveCompleted — moveCompleted 발행 뒤).
    virtual void OnMoveCompleted(AiRequestId requestId,
                                 const PathFollowingResult& result) noexcept {
        (void)requestId;
        (void)result;
    }

    // brain이 있으면 Cleanup한다(UE CleanupBrainComponent — UnPossess가 부른다).
    virtual void CleanupBrainComponent() noexcept;

    // UE AAIController::OnPossess(AIC:484): 기반 → 경로 추종 Initialize → wantsPlayerState면
    // Playing → startAiLogicOnPossess면 brain StartLogic. 재정의는 AiController::OnPossess를 불러야
    // 한다.
    Result<void> OnPossess(ObjectHandle pawn) noexcept override;
    // UE OnUnPossess(AIC:540): 기반 → 경로 추종 Cleanup → stopAiLogicOnUnpossess면
    // CleanupBrainComponent.
    void OnUnPossess() noexcept override;
    // 경로 추종에 새 Pawn을 알린다(UE OnNewPawn 구독 — PFC:659). 재정의는 AiController::OnNewPawn을
    // 불러야 한다.
    void OnNewPawn(ObjectHandle pawn) noexcept override;
    // 기반 간선 뒤 Pawn 이동 컴포넌트 OnTick을 경로 추종 OnTick 뒤로 한다(ERD127).
    void AddPawnTickDependency(ObjectHandle pawn) noexcept override;
    void RemovePawnTickDependency(ObjectHandle pawn) noexcept override;

    // OnControllerTick → UpdateControlRotation(dt, true)(UE AIC:58).
    void OnTick(const TickContext& context) noexcept final;
    // 경로 추종 끝 구독, brain 찾기.
    Result<void> OnFrameworkPostAwake() noexcept final;
    void OnFrameworkEndPlay(EndPlayReason reason) noexcept final;

private:
    // focus 칸이다(UE FFocusKnowledge::FFocusItem — actor는 약한 참조, 위치는 없을 수 있다).
    struct FocusItem {
        ObjectHandle actor;
        Optional<Vec3d> position;
    };

    // 살아 있는(파괴 대기가 아닌) Actor인지다.
    bool IsLiveActor(ObjectHandle actor) const noexcept;
    // 경로 추종 requestFinished 구독이 부른다: moveCompleted → OnMoveCompleted(AIC:985–989).
    void HandleMoveFinished(AiRequestId requestId, const PathFollowingResult& result) noexcept;

    ROCKS_NATIVE() Array<FocusItem> focus_;
    ROCKS_NATIVE() ObjectHandle brain_;
    ROCKS_PROPERTY(ReadOnly, Name = "startAiLogicOnPossess", Edit, Category = "AI",
                   Help = "Start the brain logic when a pawn is possessed.")
    bool startAiLogicOnPossess_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "stopAiLogicOnUnpossess", Edit, Category = "AI",
                   Help = "Clean up the brain when the pawn is unpossessed.")
    bool stopAiLogicOnUnpossess_ = true;
    ROCKS_PROPERTY(ReadOnly, Name = "allowStrafe", Edit, Category = "AI",
                   Help = "Keep focus on the goal actor while moving.")
    bool allowStrafe_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "setControlRotationFromPawnOrientation", Edit, Category = "AI",
                   Help = "Use the pawn rotation as control rotation when there is no focus.")
    bool setControlRotationFromPawnOrientation_ = true;
    ROCKS_PROPERTY(ReadOnly, Name = "skipRootComponentUpdate", Edit, Category = "AI",
                   Help = "Do not copy the control rotation to an absolute-rotation root.")
    bool skipRootComponentUpdate_ = false;
};

} // namespace rocks
