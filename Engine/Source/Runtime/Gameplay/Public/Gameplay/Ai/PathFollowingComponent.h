#pragma once

#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <Gameplay/Ai/AiRequestId.h>
#include <Gameplay/Ai/PathFollowingResult.h>
#include <Gameplay/Ai/PathFollowingTypes.h>
#include <Meta/Annotations.h>
#include <Object/Event.h>
#include <World/Movement/PathFollowingAgentComponent.h>

namespace rocks {

// Pawn을 경로를 따라 움직이는 컴포넌트다(UE UPathFollowingComponent — Docs/Design/EngineRuntime
// 39.4절). AiController가 subobject로 가진다. 소유가 Pawn이면 그 Pawn, Controller면 그 Pawn의 첫
// NavMovementComponent에 연결하고(이동 컴포넌트의 경로 추종 = 이 컴포넌트), 요청을 받으면
// Moving으로 구간마다 이동 컴포넌트에 속도·입력을 넣는다. 요청이 끝나면 상태를 초기화한 뒤
// requestFinished(id, 결과)를 발행한다(받는 쪽이 새 요청을 해도 된다).
//
// Tick은 Moving일 때만 켜진다(UE bTickComponentOnlyWhenMoving). 이동 요청·구간·도착 판정은 CR39c가
// 더한다.
//
// 사용 예:
//   pathFollowing.requestFinished.TryAddLambda(
//       [](AiRequestId id, const PathFollowingResult& result) noexcept { ... });
//   pathFollowing.AbortMove(self, PathFollowingResultFlags::UserAbort);
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_GAMEPLAY_API PathFollowingComponent : public PathFollowingAgentComponent {
    ROCKS_GENERATED_BODY()

public:
    // 기본 도착 반경 = agent 반경 × 이 값이다(UE SetNavMovementInterface — PFC:705).
    static constexpr double DefaultAcceptanceRadiusRatio = 0.1;
    // move focus를 목적지에서 이동 방향으로 이만큼(cm) 앞에 둔다(UE FAIConfig::Navigation::
    // FocalPointDistance).
    static constexpr double MoveFocusDistance = 500.0;

    explicit PathFollowingComponent(Allocator& allocator) noexcept;
    ~PathFollowingComponent() noexcept override;

    // --- 이동 연결(UE PFC:642–673, 692–726, 1496–1519) ---

    // 이동 연결을 다시 찾는다(UE Initialize — AiController OnPossess가 부른다).
    void Initialize() noexcept;
    // 연결을 풀고 상태를 초기화한다(UE Cleanup — UnPossess가 부른다, 진행 중 요청은 알림 없이
    // 버린다).
    void Cleanup() noexcept;
    // 조종 Pawn이 바뀌었다(UE OnNewPawn — 연결을 다시 찾는다).
    void OnNewPawn(ObjectHandle pawn) noexcept;

    // 연결이 없거나 force면 Pawn(소유가 Pawn이면 그것, 아니면 소유 Controller의 Pawn)의 첫
    // NavMovementComponent에 연결한다. 연결이 있으면 참이다(UE UpdateMovementComponent).
    bool UpdateMovementComponent(bool force) noexcept;

    // 연결을 바꾼다(UE SetNavMovementInterface): 옛 연결의 경로 추종이 이 컴포넌트면 풀고, 새
    // 연결이 있으면 기본 도착 반경을 계산하고 그 경로 추종을 이 컴포넌트로 한다. null은 해제다.
    // movement가 NavMovementComponent가 아니면 해제와 같다.
    void SetNavMovement(ObjectHandle movement) noexcept;

    // 연결한 이동 컴포넌트다(없으면 null).
    ObjectHandle NavMovement() const noexcept {
        return navMovement_;
    }

    // --- 요청 끝내기(UE PFC:458–493) ---

    // 진행 중 요청을 끝낸다(UE AbortMove): Idle이 아니고 id가 지금 요청과 같으면(Current는
    // 무엇이든) OnPathFinished(Aborted, flags & UserAbortFlagMask). velocityMode가 Reset이면 끝날
    // 때 속도를 0으로 한다. instigator는 끝낸 쪽(로그용)이다.
    void
    AbortMove(ObjectHandle instigator, uint16 flags, AiRequestId id = AiRequestId::Current(),
              PathFollowingVelocityMode velocityMode = PathFollowingVelocityMode::Reset) noexcept;

    // 새 요청 id를 받고 바로 code로 끝낸다(UE RequestMoveWithImmediateFinish): 진행 중이면 먼저
    // Aborted·NewRequest로 끝낸다. 받은 id를 돌려준다.
    AiRequestId RequestMoveWithImmediateFinish(
        PathFollowingResultCode code,
        PathFollowingVelocityMode velocityMode = PathFollowingVelocityMode::Reset) noexcept;

    // --- 읽기 ---

    PathFollowingStatus Status() const noexcept {
        return status_;
    }

    // 지금 요청 id다(없으면 Invalid).
    AiRequestId CurrentRequestId() const noexcept {
        return currentRequestId_;
    }

    // 지금 요청의 도착 반경(cm)이다.
    double AcceptanceRadius() const noexcept {
        return acceptanceRadius_;
    }

    // 요청 반경 −1이 쓰는 값(agent 반경 × 0.1 — 연결 때 계산)이다.
    double DefaultAcceptanceRadius() const noexcept {
        return defaultAcceptanceRadius_;
    }

    // 마지막 요청이 목표에 닿아 끝났고 지금 Idle인지다(UE DidMoveReachGoal).
    bool DidMoveReachGoal() const noexcept {
        return lastMoveReachedGoal_ && status_ == PathFollowingStatus::Idle;
    }

    // 끝날 때 속도를 0으로 하는지다(UE bStopMovementOnFinish — 기본 참).
    bool StopsMovementOnFinish() const noexcept {
        return stopMovementOnFinish_;
    }

    void SetStopMovementOnFinish(bool stop) noexcept {
        stopMovementOnFinish_ = stop;
    }

    // Idle일 때만 마지막 이동 결과를 바꾼다(UE SetLastMoveAtGoal).
    void SetLastMoveAtGoal(bool atGoal) noexcept {
        if (status_ == PathFollowingStatus::Idle) {
            lastMoveReachedGoal_ = atGoal;
        }
    }

    // 지금 목적지(구간 끝)다. 요청이 없으면 비었다.
    const Optional<Vec3d>& CurrentTargetLocation() const noexcept {
        return currentDestination_;
    }

    // 지금 구간 방향(단위)이다.
    const Vec3d& CurrentDirection() const noexcept {
        return moveSegmentDirection_;
    }

    // 목표 Actor다(없으면 null).
    ObjectHandle MoveGoal() const noexcept {
        return destinationActor_;
    }

    // move focus 위치다(UE GetMoveFocus): allowStrafe이고 목표 Actor가 살아 있으면 그 위치, 아니면
    // 목적지 + 방향 × MoveFocusDistance. 목적지가 없으면 비었다.
    Optional<Vec3d> MoveFocus(bool allowStrafe) const noexcept;

    // --- 이동 컴포넌트 hook(PathFollowingAgentComponent) ---

    // 이동이 멈췄다 — 진행 중 요청을 MovementStop으로 끝낸다(UE OnUnableToMove).
    void OnUnableToMove(ObjectHandle instigator) noexcept override;
    // 떨어지기 시작했다 — link 걷기 표지를 끈다(UE OnStartedFalling).
    void OnStartedFalling() noexcept override;
    bool IsFollowingNavLink() const noexcept override {
        return walkingNavLinkStart_;
    }

    // 요청이 끝났다(UE OnRequestFinished — 상태 초기화 뒤 발행).
    ROCKS_PROPERTY(Category = "AI", Params = "requestId,result")
    Event<AiRequestId, const PathFollowingResult&> requestFinished;

protected:
    // 요청을 끝낸다(UE OnPathFinished — PFC:578): 결과 기억 → Reset → move focus → 멈춤 →
    // requestFinished. 재정의는 PathFollowingComponent::OnPathFinished를 불러야 한다.
    virtual void OnPathFinished(const PathFollowingResult& result) noexcept;

    // 상태를 바꾸고 Moving일 때만 Tick을 켠다(UE SetStatus).
    void SetStatus(PathFollowingStatus status) noexcept;
    // 요청 상태를 비운다(UE Reset — PFC:801).
    void Reset() noexcept;
    // 소유가 AiController면 Moving일 때 Move 칸에 move focus를 두고 Idle이면 비운다(UE
    // UpdateMoveFocus).
    void UpdateMoveFocus() noexcept;
    // stopMovementOnFinish이고 연결·권한이 있고 가속 추종이 아니다(UE
    // ShouldStopMovementOnPathFinished).
    bool ShouldStopMovementOnPathFinished() const noexcept;
    // 이동 권한이 있는지다(UE HasMovementAuthority — 네트워크 단계 전에는 늘 참, ERD86).
    bool HasMovementAuthority() const noexcept {
        return true;
    }

    // 다음 요청 id를 지금 요청으로 한다(UE StoreRequestId — 컴포넌트마다 1부터, ERD128).
    AiRequestId StoreRequestId() noexcept;

    Result<void> OnRegister() noexcept override;

private:
    ROCKS_NATIVE() PathFollowingStatus status_ = PathFollowingStatus::Idle;
    ROCKS_NATIVE() AiRequestId currentRequestId_;
    ROCKS_NATIVE() uint32 nextRequestId_ = 1;
    ROCKS_NATIVE() ObjectHandle navMovement_;
    ROCKS_NATIVE() ObjectHandle destinationActor_;
    ROCKS_NATIVE() Optional<Vec3d> currentDestination_;
    ROCKS_NATIVE() Vec3d moveSegmentDirection_;
    ROCKS_NATIVE() double acceptanceRadius_ = 0.0;
    ROCKS_NATIVE() double defaultAcceptanceRadius_ = 0.0;
    ROCKS_NATIVE() bool reachTestIncludesAgentRadius_ = true;
    ROCKS_NATIVE() bool reachTestIncludesGoalRadius_ = true;
    ROCKS_NATIVE() bool collidedWithGoal_ = false;
    ROCKS_NATIVE() bool walkingNavLinkStart_ = false;
    ROCKS_NATIVE() bool lastMoveReachedGoal_ = false;
    // 요청마다 정하는 실행 상태다(UE bStopMovementOnFinish — 속성이 아니다).
    ROCKS_NATIVE() bool stopMovementOnFinish_ = true;
};

} // namespace rocks
