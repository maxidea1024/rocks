#pragma once

#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Math/Vector3.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Gameplay/Ai/AiMoveRequest.h>
#include <Gameplay/Ai/AiRequestId.h>
#include <Gameplay/Ai/AiRequestPriority.h>
#include <Gameplay/Ai/AiResourceLock.h>
#include <Gameplay/Ai/PathFollowingReachTest.h>
#include <Gameplay/Ai/PathFollowingResult.h>
#include <Gameplay/Ai/PathFollowingTypes.h>
#include <Meta/Annotations.h>
#include <Object/Event.h>
#include <World/Movement/PathFollowingAgentComponent.h>
#include <World/Navigation/NavAgentProperties.h>
#include <World/Navigation/NavLocation.h>
#include <World/Navigation/NavPath.h>
#include <World/Navigation/NavPathEvent.h>
#include <World/Navigation/NavPathQuery.h>
#include <World/Navigation/NavPathResult.h>
#include <World/Navigation/NavPathWatchId.h>
#include <World/Navigation/NavQueryFilter.h>

namespace rocks {

class PathFollowingComponent;

// 경로 추종이 이동 컴포넌트에 넘기기 직전의 속도·입력을 고치는 delegate다(UE PostProcessMove).
using PathFollowingPostProcessMove = Delegate<void(PathFollowingComponent&, Vec3d&)>;

// Pawn을 경로를 따라 움직이는 컴포넌트다(UE UPathFollowingComponent — Docs/Design/EngineRuntime
// 39.4절). AiController가 subobject로 가진다. 소유가 Pawn이면 그 Pawn, Controller면 그 Pawn의 첫
// NavMovementComponent에 연결하고(이동 컴포넌트의 경로 추종 = 이 컴포넌트), RequestMove로 경로를
// 받으면 Moving으로 구간마다 이동 컴포넌트에 속도(RequestDirectMove)나 입력(RequestPathMove —
// 가속 추종)을 넣는다. 끝 판정은 목표 충돌·정밀 도착·구간 도착·막힘이다. 요청이 끝나면 상태를
// 초기화한 뒤 requestFinished(id, 결과)를 발행한다(받는 쪽이 새 요청을 해도 된다).
//
// Tick은 Moving일 때만 켜진다(UE bTickComponentOnlyWhenMoving). Tick = UpdatePathSegment(끝·다음
// 구간 판정) → 여전히 Moving이면 FollowPathSegment(dt). 이동 컴포넌트 Tick은 이 Tick 뒤다(ERD127).
//
// 사용 예:
//   NavPathResult found = navigation.FindPath(query, agent);
//   const AiRequestId id = pathFollowing.RequestMove(AiMoveRequest::ToLocation(goal),
//                                                    Move(found.path));
//   pathFollowing.requestFinished.TryAddLambda(
//       [](AiRequestId id, const PathFollowingResult& result) noexcept { ... });
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Path Following", HiddenInPicker)
class ROCKS_GAMEPLAY_API PathFollowingComponent : public PathFollowingAgentComponent {
    ROCKS_GENERATED_BODY()

public:
    // 기본 도착 반경 = agent 반경 × 이 값이다(UE SetNavMovementInterface — PFC:705).
    static constexpr double DefaultAcceptanceRadiusRatio = 0.1;
    // move focus를 목적지에서 이동 방향으로 이만큼(cm) 앞에 둔다(UE FAIConfig::Navigation::
    // FocalPointDistance).
    static constexpr double MoveFocusDistance = 500.0;
    // 정밀 도착 판정의 agent 반경·반 높이 배수 기본이다(UE
    // MinAgentRadiusPct·MinAgentHalfHeightPct).
    static constexpr double DefaultMinAgentRadiusPct = 1.1;
    static constexpr double DefaultMinAgentHalfHeightPct = 1.05;
    // 막힘 감지 기본: 표본이 모두 중심에서 이 거리(cm) 안이면 막힘, 표본 간격(초), 표본 수.
    static constexpr double DefaultBlockDetectionDistance = 10.0;
    static constexpr double DefaultBlockDetectionInterval = 0.5;
    static constexpr uint32 DefaultBlockDetectionSampleCount = 10;
    // 처음 제동 거리(cm)다(UE CachedBrakingDistance).
    static constexpr double DefaultBrakingDistance = 100.0;
    // 구간 끝 판정의 agent 반경 배수다(모서리를 정확히 돌게 — UE HasReachedCurrentTarget 0.05).
    static constexpr double CurrentTargetAgentRadiusPct = 0.05;
    // 멈춘 뒤 이만큼(반 높이 배) 위아래로 움직였으면 재개 때 구간을 다시 고른다(UE
    // ShouldCheckPathOnResume).
    static constexpr double ResumeHeightRatio = 0.5;
    // 지금 navmesh 위치를 다시 투영하는 이동 거리(cm)다(UE GetCurrentNavLocation 1.0).
    static constexpr double NavLocationTolerance = 1.0;
    // 구간 시작·끝이 같은 점으로 보는 거리(cm)다(UE FVector::Equals 기본 UE_KINDA_SMALL_NUMBER).
    static constexpr double SamePointTolerance = 1.0e-4;
    // 정밀 도착 판정 시작 점 값: Reset 뒤 −1(구간마다 본다, UE INDEX_NONE), NeverPreciseCheck면
    // 보지 않는다(UE MAX_int32). 감속 구간 −1은 아직 계산하지 않음이다.
    static constexpr int64 NoPathIndex = -1;
    static constexpr int64 NeverPreciseCheck = NumericLimits<int64>::Max();
    // 목표 Actor 이동을 보는 간격(초)과 다시 찾는 거리(cm)다(UE ObservedPathsTickInterval·
    // SetGoalActorObservation(…, 100) — 39.5절 ERD125).
    static constexpr double GoalObservationInterval = 0.5;
    static constexpr double GoalObservationTetherDistance = 100.0;

    explicit PathFollowingComponent(Allocator& allocator) noexcept;
    ~PathFollowingComponent() noexcept override;

    // --- 이동 연결(UE PFC:642–673, 692–726, 1496–1519) ---

    // 이동 연결을 다시 찾는다(UE Initialize — AiController OnPossess가 부른다, Pawn이 소유하면 소유
    // 코드가 부른다). 파생은 부모를 먼저 부른다(crowd 등록 — EngineRuntime 42.5.2절).
    virtual void Initialize() noexcept;
    // 연결과 Pawn actorHit 구독을 풀고 상태를 초기화한다(UE Cleanup — UnPossess가 부른다, 진행 중
    // 요청은 알림 없이 버린다). 파생은 부모를 먼저 부른다.
    virtual void Cleanup() noexcept;
    // 조종 Pawn이 바뀌었다(UE OnNewPawn — 연결을 다시 찾는다).
    void OnNewPawn(ObjectHandle pawn) noexcept;

    // 연결이 없거나 force면 Pawn(소유가 Pawn이면 그것, 아니면 소유 Controller의 Pawn)의 actorHit을
    // 구독하고(옛 Pawn 구독은 푼다) 첫 NavMovementComponent에 연결한다. 연결이 있으면 참이다(UE
    // UpdateMovementComponent).
    virtual bool UpdateMovementComponent(bool force) noexcept;

    // 연결을 바꾼다(UE SetNavMovementInterface): 옛 연결의 경로 추종이 이 컴포넌트면 풀고, 새
    // 연결이 있으면 기본 도착 반경을 계산하고 그 경로 추종을 이 컴포넌트로 한다. null은 해제다.
    // movement가 NavMovementComponent가 아니면 해제와 같다. 그 이동이 이미 다른 살아 있는 경로
    // 추종 컴포넌트를 쓰면 Warning을 남기고 그 컴포넌트의 연결을 끊는다(42.5.2절 — UE는 조용히
    // 나중 것이 이긴다).
    void SetNavMovement(ObjectHandle movement) noexcept;

    // 연결한 이동 컴포넌트다(없으면 null).
    ObjectHandle NavMovement() const noexcept {
        return navMovement_;
    }

    // --- 요청(UE PFC:351–576) ---

    // path를 따라 움직이기 시작한다(UE RequestMove). 받은 요청 id를 돌려준다. Invalid 돌려줌:
    // 경로 점이 2개 미만, 도착 반경(−1이면 기본)이 음수·비유한, 이동 연결 없음(Warning). 진행 중
    // 요청은 Aborted·NewRequest로 끝낸다(속도 유지). request.goalActor가 있으면 마지막 구간에서 그
    // Actor로 간다(moveToGoalOnLastSegment). filter는 repath filter가 있으면 그것, 없으면
    // request.filter의 사본을 둔다(할당 실패는 기본 filter로 Warning). repath가 있으면 사본을 두고
    // 통로가 있는 경로를 NavigationSystem::WatchPath로 관찰하며(내비 바뀜 다시 찾기), Actor 목표면
    // 그 이동도 본다(39.5절). OnPathUpdated hook이 새 요청을 했으면 그 id를 돌려준다.
    AiRequestId RequestMove(const AiMoveRequest& request, NavPath&& path,
                            const NavPathQuery* repath = nullptr) noexcept;

    // 진행 중 요청을 끝낸다(UE AbortMove): Idle이 아니고 id가 지금 요청과 같으면(Current는
    // 무엇이든) OnPathFinished(Aborted, flags & UserAbortFlagMask). velocityMode가 Reset이면 끝날
    // 때 속도를 0으로 한다. instigator는 끝낸 쪽(로그용)이다.
    virtual void
    AbortMove(ObjectHandle instigator, uint16 flags, AiRequestId id = AiRequestId::Current(),
              PathFollowingVelocityMode velocityMode = PathFollowingVelocityMode::Reset) noexcept;

    // 새 요청 id를 받고 바로 code로 끝낸다(UE RequestMoveWithImmediateFinish): 진행 중이면 먼저
    // Aborted·NewRequest로 끝낸다. 받은 id를 돌려준다.
    AiRequestId RequestMoveWithImmediateFinish(
        PathFollowingResultCode code,
        PathFollowingVelocityMode velocityMode = PathFollowingVelocityMode::Reset) noexcept;

    // 지금 요청을 멈춘다(UE PauseMove): 이미 Paused면 아무것도. id가 맞으면 Reset일 때 속도를
    // 0으로 하고 멈춘 발 위치·경로 판을 기억한 뒤 Paused(Tick 끔).
    virtual void
    PauseMove(AiRequestId id = AiRequestId::Current(),
              PathFollowingVelocityMode velocityMode = PathFollowingVelocityMode::Reset) noexcept;
    // 멈춘 요청을 잇는다(UE ResumeMove): id가 유효하고 맞을 때만. 경로 위면 Moving(멈춘 뒤 agent
    // 반경 이상 또는 반 높이 × 0.5 이상 움직였거나 경로가 바뀌었으면 구간을 다시 고른다), 아니면
    // OffPath로 끝낸다.
    virtual void ResumeMove(AiRequestId id = AiRequestId::Current()) noexcept;

    // --- 자원 잠금(UE IAIResourceInterface — Docs/Design/AiRuntime 7.6절) ---

    // priority로 이동을 잠근다(UE LockResource). 전에 잠기지 않았으면 Info "Locking Move by source
    // {Names}" 뒤 지금 요청을 멈춘다(PauseMove(Current, Reset)). BrainComponent와 같은 이름이다.
    //   pathFollowing.LockResource(AiRequestPriority::Logic);   // 판단 task 동안 이동을 멈춘다
    void LockResource(AiRequestPriority priority) noexcept;
    // priority 잠금을 푼다(UE ClearResourceLock). 잠겼다가 다 풀리면 Info "Unlocking Move" 뒤
    // ResumeMove()다.
    void ClearResourceLock(AiRequestPriority priority) noexcept;
    // 모든 잠금을 푼다(UE ForceUnlockResource). 잠겼었으면 Info "Unlocking Move - forced" 뒤
    // ResumeMove()다.
    void ForceUnlockResource() noexcept;

    bool IsResourceLocked() const noexcept {
        return resourceLock_.IsLocked();
    }

    // 지금 위치가 경로 위인지다(UE IsOnPath): 직선 경로(통로 빈)면 참, 아니면 CurrentNavLocation의
    // 다각형이 통로에 있는지. 경로가 없으면 거짓.
    virtual bool IsOnPath() const noexcept;

    // --- 도착 판정(UE PFC:1163–1391) ---

    // 멈춘 agent가 point에 닿았는지다(UE HasReached — 이른 판정, radius −1은 기본 반경).
    bool HasReached(const Vec3d& point, PathFollowingReachMode mode,
                    double radius = AiMoveRequest::DefaultAcceptanceRadius) const noexcept;
    // 멈춘 agent가 Actor에 닿았는지다. Pawn 목표는 MoveGoalReachTest 값(useNavAgentGoalLocation이면
    // nav agent 위치 기준), 아니면 Actor 위치·반경 0. 살아 있지 않으면 거짓.
    bool HasReached(ObjectHandle goal, PathFollowingReachMode mode,
                    double radius = AiMoveRequest::DefaultAcceptanceRadius,
                    bool useNavAgentGoalLocation = true) const noexcept;
    // 요청 목표에 닿았는지다(도착 표지 둘에서 판정 방식을 고른다).
    bool HasReached(const AiMoveRequest& request) const noexcept;

    // 지금 구간의 도착 판정에 쓰는 값이다(UE DebugReachTest — Docs/Design/AiRuntime 15.2절).
    // 마지막 구간이면 목적지, 아니면 구간 끝을 본다. 이동 중이 아니면 비었다. 진단용이다.
    Optional<PathFollowingReachTest> ReachTest() const noexcept;

    // 표본이 꽉 찼고 모두 중심에서 막힘 거리 안인지다(UE IsBlocked).
    bool IsBlocked() const noexcept;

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

    // 도착 반경을 바꾸고 정밀 판정 시작 점을 다시 계산한다(UE SetAcceptanceRadius).
    void SetAcceptanceRadius(double radius) noexcept;

    // 요청 반경 −1이 쓰는 값(agent 반경 × 0.1 — 연결 때 계산)이다.
    double DefaultAcceptanceRadius() const noexcept {
        return defaultAcceptanceRadius_;
    }

    // 마지막 요청이 목표에 닿아 끝났고(부분 경로 아님) 지금 Idle인지다(UE DidMoveReachGoal).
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

    // 지금 목적지(구간 끝 또는 마지막 구간의 목표 Actor 위치)다. 요청이 없으면 비었다.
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
    virtual Optional<Vec3d> MoveFocus(bool allowStrafe) const noexcept;

    // 따르는 경로다(없으면 null). 다음 요청·끝까지 유효하다.
    const NavPath* Path() const noexcept {
        return hasPath_ ? &path_ : nullptr;
    }

    // 경로가 있고 점이 둘 이상인지다(UE HasValidPath).
    bool HasValidPath() const noexcept {
        return hasPath_ && path_.points.Size() > 1;
    }

    // 경로가 있고 부분 경로인지다(UE HasPartialPath).
    bool HasPartialPath() const noexcept {
        return hasPath_ && path_.partial;
    }

    // 경로가 있고 통로가 빈 직선 경로인지다(UE HasDirectPath).
    bool HasDirectPath() const noexcept {
        return hasPath_ && path_.corridor.IsEmpty();
    }

    // 지금 구간 시작·끝 점 번호다(UE GetCurrentPathIndex·GetNextPathIndex).
    int64 CurrentPathIndex() const noexcept {
        return moveSegmentStartIndex_;
    }

    int64 NextPathIndex() const noexcept {
        return moveSegmentEndIndex_;
    }

    // 마지막 가속 추종 입력이다(UE GetCurrentMoveInput).
    const Vec3d& CurrentMoveInput() const noexcept {
        return currentMoveInput_;
    }

    // 마지막 가속 추종이 감속 중이었는지다(UE IsDecelerating).
    bool IsDecelerating() const noexcept {
        return decelerating_;
    }

    // 감속을 시작할 구간 시작 점이다(−1이면 계산 전 — 시험·진단).
    int64 DecelerationSegmentIndex() const noexcept {
        return decelerationSegmentIndex_;
    }

    // 정밀 도착 판정을 시작할 점이다(39.4절 — 시험·진단).
    int64 PreciseAcceptanceCheckStartIndex() const noexcept {
        return preciseCheckStartIndex_;
    }

    // 지금 구간 시작 점이 off-mesh link인지다(UE HasStartedNavLinkMove).
    bool HasStartedNavLinkMove() const noexcept {
        return walkingNavLinkStart_;
    }

    // 지금 구간 시작 점이 off-mesh link인지 경로에서 다시 본다(UE IsCurrentSegmentNavigationLink).
    bool IsCurrentSegmentNavigationLink() const noexcept;

    // 경로 관찰 id다(관찰하지 않으면 InvalidNavPathWatchId).
    NavPathWatchId PathWatchId() const noexcept {
        return watchId_;
    }

    // 경로가 죽어 다시 찾기를 기다리는 중인지다(옛 점을 계속 따른다 — UE IsWaitingForRepath).
    bool IsWaitingForRepath() const noexcept {
        return waitingForRepath_;
    }

    // link 걷기 중이라 미룬 새 경로가 있는지다(39.5절).
    bool HasPendingPathUpdate() const noexcept {
        return hasPendingPath_;
    }

    // 목표 Actor 이동을 보는 중인지다.
    bool IsObservingGoal() const noexcept {
        return observingGoal_;
    }

    // 연결한 이동 컴포넌트의 경로 agent 속성이다(없으면 기본 — navmesh 고르기).
    NavAgentProperties AgentProperties() const noexcept;
    // 연결한 이동 컴포넌트 소유 Pawn의 nav agent 위치다(없으면 비었다).
    Optional<Vec3d> AgentNavLocation() const noexcept;

    // AiController가 경로 찾기 질의를 만든 뒤 부른다(UE OnPathfindingQuery — 기본 없음).
    virtual void OnPathfindingQuery(NavPathQuery& query) noexcept {
        (void)query;
    }

    // 발 위치의 navmesh 위치다(UE GetCurrentNavLocation): 발이 지난 투영보다 1 cm 넘게 움직였을
    // 때만 충돌 원기둥 반 크기로 다시 투영한다. 이동 연결·NavigationSystem이 없거나 투영 실패면
    // 다각형이 없다.
    NavLocation CurrentNavLocation() const noexcept;

    // --- 설정(39.4절 표) ---

    double MinAgentRadiusPct() const noexcept {
        return minAgentRadiusPct_;
    }

    double MinAgentHalfHeightPct() const noexcept {
        return minAgentHalfHeightPct_;
    }

    // 정밀 도착 배수를 바꾼다(UE SetPreciseReachThreshold). 오류: 음수·비유한은 InvalidArgument.
    Result<void> SetPreciseReachThreshold(double agentRadiusPct,
                                          double agentHalfHeightPct) noexcept;

    // 막힘 감지 값을 바꾸고 표본을 비운다(UE SetBlockDetection). 오류: 거리·간격이 음수·비유한이면
    // InvalidArgument.
    Result<void> SetBlockDetection(double distance, double interval, uint32 sampleCount) noexcept;
    // 막힘 감지를 켜고 끄고 표본을 비운다(UE SetBlockDetectionState).
    void SetBlockDetectionState(bool enable) noexcept;

    bool UsesBlockDetection() const noexcept {
        return useBlockDetection_;
    }

    // 마지막 구간에서 목표 Actor로 가는지·그 목표를 navmesh raycast로 자르는지다.
    bool MovesToGoalOnLastSegment() const noexcept {
        return moveToGoalOnLastSegment_;
    }

    void SetMoveToGoalOnLastSegment(bool move) noexcept {
        ChangeField(&PathFollowingComponent::AssignMoveToGoalOnLastSegment, move);
    }

    bool MovesToGoalClampedToNavigation() const noexcept {
        return moveToGoalClampedToNavigation_;
    }

    void SetMoveToGoalClampedToNavigation(bool clamp) noexcept {
        ChangeField(&PathFollowingComponent::AssignMoveToGoalClampedToNavigation, clamp);
    }

    // 중간 경로점·link 시작점 도착 반경(cm)이다. 오류: 음수·비유한은 InvalidArgument.
    Result<void> SetPathPointAcceptanceRadius(double radius) noexcept;
    Result<void> SetNavLinkAcceptanceRadius(double radius) noexcept;

    // 넘기기 직전 속도·입력을 고치는 delegate를 둔다(빈 delegate는 해제).
    void SetPostProcessMove(PathFollowingPostProcessMove&& process) noexcept {
        postProcessMove_ = Move(process);
    }

    // --- 이동 컴포넌트 hook(PathFollowingAgentComponent) ---

    // 이동이 멈췄다 — 진행 중 요청을 MovementStop으로 끝낸다(UE OnUnableToMove).
    void OnUnableToMove(ObjectHandle instigator) noexcept override;
    // 떨어지기 시작했다 — link 걷기 표지를 끈다(UE OnStartedFalling).
    void OnStartedFalling() noexcept override;
    bool IsFollowingNavLink() const noexcept override {
        return walkingNavLinkStart_;
    }

    // 경로를 따라 움직이는 Actor다(주인이 Controller면 그 Pawn — UE NotifySmartLinkReached의
    // PathOwner, AiRuntime 10.2절 AID62). Pawn이 없으면 null이다.
    ObjectHandle MovingActor() const noexcept override;

    // --- smart link(Docs/Design/AiRuntime 10.6절 — UE 같은 이름) ---

    // link(INavLinkCustom 객체 — null이면 이전 link만 끝낸다)를 쓰기 시작한다(UE
    // StartUsingCustomLink): 이전 link가 있으면 끝을 알리고, 새 link가 사용자 이동을 맡지 않으면
    // 비운다. destination은 link 끝 점(cm)이다.
    virtual void StartUsingCustomLink(ObjectHandle link, const Vec3d& destination) noexcept;
    // 지금 link와 같으면 끝을 알리고 비운다(UE FinishUsingCustomLink).
    void FinishUsingCustomLink(ObjectHandle link) noexcept override;

    // 사용자 이동 중인 smart link다(없으면 null — UE CurrentCustomLinkOb).
    ObjectHandle CurrentCustomLink() const noexcept {
        return currentCustomLink_;
    }

    // 요청이 끝났다(UE OnRequestFinished — 상태 초기화 뒤 발행).
    ROCKS_PROPERTY(Category = "AI", Params = "requestId,result")
    Event<AiRequestId, const PathFollowingResult&> requestFinished;

protected:
    // 재생성 뒤 반사 밖 native handle을 새 객체로 옮긴다(Docs/Design/EngineRuntime 41장).
    uint32 RemapRegenerationHandles(ActorRegenerationRemap remap, void* user) noexcept override;

#if ROCKS_WITH_EDITOR_DATA
    Result<void> SettleEditedField(Guid field) noexcept override;
#endif

    // 요청을 끝낸다(UE OnPathFinished — PFC:578): 결과 기억 → Reset → move focus → 멈춤 →
    // requestFinished. 재정의는 PathFollowingComponent::OnPathFinished를 불러야 한다.
    virtual void OnPathFinished(const PathFollowingResult& result) noexcept;
    // 경로를 받았다(UE OnPathUpdated — RequestMove가 요청 값을 넣기 전에 부른다, 기본 없음).
    virtual void OnPathUpdated() noexcept {
    }

    // 구간 하나를 마쳤다(UE OnSegmentFinished — 기본 없음).
    virtual void OnSegmentFinished() noexcept {
    }

    // 구간 끝 점 번호다(UE DetermineCurrentTargetPathPoint — 기본 start + 1).
    virtual int64 DetermineCurrentTargetPathPoint(int64 start) noexcept {
        return start + 1;
    }

    // 끝·다음 구간·막힘을 판정한다(UE UpdatePathSegment — PFC:977).
    virtual void UpdatePathSegment() noexcept;
    // 지금 구간으로 이동 컴포넌트에 속도·입력을 넣는다(UE FollowPathSegment — PFC:1116).
    virtual void FollowPathSegment(double deltaSeconds) noexcept;
    // 경로 끝에 닿았는지다(UE HasReachedDestination).
    virtual bool HasReachedDestination(const Vec3d& location) const noexcept;
    // 지금 구간 끝에 닿았거나 지나쳤는지다(UE HasReachedCurrentTarget).
    virtual bool HasReachedCurrentTarget(const Vec3d& location) const noexcept;

    // 도착 판정의 목표와 여유다. HasReachedInternal의 인자다.
    struct ReachTarget {
        Vec3d goal;
        double goalRadius = 0.0;
        double goalHalfHeight = 0.0;
        double threshold = 0.0;
        double agentRadiusMul = 0.0;
    };

    // 경로 끝의 판정이다(경로에 점이 있어야 한다).
    ReachTarget DestinationReachTarget() const noexcept;

    // 원기둥 겹침 판정이다(UE HasReachedInternal): 2D 거리 ≤ threshold + goalRadius + agent 반경 ×
    // agentRadiusMul, |Z 차| ≤ goalHalfHeight + agent 반 높이 × minAgentHalfHeightPct.
    bool HasReachedInternal(const Vec3d& goal, double goalRadius, double goalHalfHeight,
                            const Vec3d& agent, double threshold,
                            double agentRadiusMul) const noexcept;

    // 상태를 바꾸고 Moving일 때만 Tick을 켠다(UE SetStatus).
    void SetStatus(PathFollowingStatus status) noexcept;
    // 요청 상태를 비운다(UE Reset — PFC:801). 경로 관찰도 끝낸다. 파생은 부모를 먼저 부른다.
    virtual void Reset() noexcept;
    // 바뀐 경로를 받는다(UE HandlePathUpdateEvent — 39.5절). Idle이거나 경로가 무효면 거짓이다.
    bool HandlePathUpdateEvent() noexcept;
    // 소유가 AiController면 Moving일 때 Move 칸에 move focus를 두고 Idle이면 비운다(UE
    // UpdateMoveFocus).
    void UpdateMoveFocus() noexcept;
    // stopMovementOnFinish이고 연결·권한이 있고 가속 추종이 아니다(UE
    // ShouldStopMovementOnPathFinished).
    bool ShouldStopMovementOnPathFinished() const noexcept;
    // 주인 Controller의 brain에 이동 끝 메시지를 보낸다(UE OnPathFinished의 FAIMessage::Send —
    // Docs/Design/AiRuntime 4.10절).
    void SendMoveFinishedMessage(World& world, AiRequestId finished,
                                 const PathFollowingResult& result) noexcept;
    // 이동 권한이 있는지다(UE HasMovementAuthority — PathFollowingComponent.h:372): 이동 연결이
    // 없거나(죽은 연결 포함) 연결된 이동이 경로 추종을 멈출 수 있다(CanStopPathFollowing — 캐릭터
    // 이동은 떨어지는 중 거짓). 권한이 없으면 도착·구간·막힘 판정과 멈출 때 속도 지우기를 하지
    // 않는다.
    bool HasMovementAuthority() const noexcept;

    // 다음 요청 id를 지금 요청으로 한다(UE StoreRequestId — 컴포넌트마다 1부터, ERD128).
    AiRequestId StoreRequestId() noexcept;

    // 경로에서 시작 구간을 고른다(UE DetermineStartingPathPoint — 39.4절). considered는 고를
    // 경로(지금 경로 — 기반은 이것만 본다)이고, null이면 새 경로 없이 다음 조각으로 넘어가는
    // 경우다(crowd 조각 — EngineRuntime 42.5.5절, 기반은 지금 경로로 고른다).
    virtual int64 DetermineStartingPathPoint(const NavPath* considered) const noexcept;
    // start에서 시작하는 구간으로 바꾼다(UE SetMoveSegment).
    virtual void SetMoveSegment(int64 start) noexcept;
    // 멈춘 뒤 다시 구간을 골라야 하는지다(UE ShouldCheckPathOnResume — 멈춘 위치에서 2D로 agent
    // 반경 이상 또는 Z로 반 높이 × 0.5 이상 움직였다, 이동 연결·발 위치가 없으면 참).
    virtual bool ShouldCheckPathOnResume() const noexcept;

    // --- 파생용 접근(EngineRuntime 42.5.2절) ---

    // 지금 목적지·구간 방향을 쓴다(UE CurrentDestination.Set·MoveSegmentDirection).
    void SetCurrentTargetLocation(const Vec3d& location) noexcept {
        currentDestination_ = location;
    }

    void SetCurrentDirection(const Vec3d& direction) noexcept {
        moveSegmentDirection_ = direction;
    }

    // 요청의 원래 목표 위치다(없으면 비었다 — UE OriginalMoveRequestGoalLocation).
    const Optional<Vec3d>& OriginalGoalLocation() const noexcept {
        return originalGoalLocation_;
    }

    // 목표 Actor와 부딪혔는지다(UE bCollidedWithGoal).
    bool HasCollidedWithGoal() const noexcept {
        return collidedWithGoal_;
    }

    // 경로가 죽었고 다시 찾지 못하는지다(다음 UpdatePathSegment가 InvalidPath로 끝낸다 — 다시 찾기
    // 대기 중이면 거짓, UE !Path->IsValid() && !IsWaitingForRepath()).
    bool IsPathInvalid() const noexcept {
        return pathInvalid_;
    }

    // 도착 판정에 agent 반경을 넣는지다(UE bReachTestIncludesAgentRadius).
    bool ReachTestIncludesAgentRadius() const noexcept {
        return reachTestIncludesAgentRadius_;
    }

    // 지금 경로를 찾은 filter다(다시 찾기 질의의 filter — 기본 filter면 null). 다음 요청까지
    // 유효하다.
    const NavQueryFilter* PathFilter() const noexcept {
        return hasFilter_ ? &filter_ : nullptr;
    }

    // 연결한 이동 컴포넌트의 발 위치다(없으면 비었다).
    Optional<Vec3d> AgentFeetLocation() const noexcept;
    // 연결한 이동 컴포넌트 소유 Actor의 충돌 원기둥이다(없으면 0).
    void AgentCylinder(double& radius, double& halfHeight) const noexcept;
    // 목표 Actor 위치다(Pawn이면 nav agent 위치, 아니면 Actor 위치 — UE TickPathObservation·
    // FNavigationPath::GetGoalLocation, 없으면 비었다).
    Optional<Vec3d> GoalObservedLocation() const noexcept;
    // 감속 구간을 다시 계산한다(UE UpdateDecelerationData).
    void UpdateDecelerationData() noexcept;
    // 마지막 구간 도착 반경이다(UE GetFinalAcceptanceRadius — 부분 경로는 경로 끝에서 원래 목표까지
    // 거리를 뺀다, 기본 반경 아래로는 내려가지 않는다). pathEnd가 null이 아니면 경로 마지막 점 대신
    // 그 점을 경로 끝으로 본다(crowd 마지막 조각 목적지 — EngineRuntime 42.5.5절).
    //   const double radius = FinalAcceptanceRadius(&partDestination);
    double FinalAcceptanceRadius(const Vec3d* pathEnd = nullptr) const noexcept;
    // 정밀 판정 시작 점이다(UE FindPreciseAcceptanceRadiusTestsStartNodeIndex).
    int64 FindPreciseAcceptanceCheckStartIndex() const noexcept;
    // 간격이 지났으면 발 위치 표본을 넣고 참이다(UE UpdateBlockDetection).
    bool UpdateBlockDetection() noexcept;
    // 표본을 비운다(UE ResetBlockDetectionData).
    void ResetBlockDetectionData() noexcept;

    Result<void> OnRegister() noexcept override;
    void OnUnregister() noexcept override;
    void OnTick(const TickContext& context) noexcept override;

private:
    // 목표 Actor를 둔다(UE SetDestinationActor — Pawn이면 move offset).
    void SetDestinationActor(ObjectHandle actor) noexcept;
    // 목표 Actor의 도착 위치다(nav agent 위치를 목표 회전으로 offset만큼 — Pawn이 아니면 Actor
    // 위치).
    Optional<Vec3d> GoalActorLocation(const Vec3d& offset, double* goalRadius,
                                      double* goalHalfHeight) const noexcept;
    // Pawn actorHit 구독을 푼다.
    // pawn의 actorHit에 부딪힘 처리기를 건다(실패는 Warning).
    void SubscribeActorHit(ObjectHandle pawn) noexcept;
    void UnsubscribeActorHit() noexcept;
    // 구독한 actorHit에서 상대가 목표 Actor면 목표 충돌 표지를 켠다(UE OnActorBump).
    void OnActorBump(ObjectHandle other) noexcept;

    // 통로가 있는 지금 경로를 다시 찾기 질의 사본으로 관찰한다(실패는 WatchPath의 Warning).
    void WatchCurrentPath() noexcept;
    // 경로 관찰을 끝낸다.
    void UnwatchCurrentPath() noexcept;
    // 관찰 사건이다(Navigation Tick 끝 — 표지와 경로 바꾸기만 한다).
    void OnWatchedPathEvent(NavPathWatchId id, NavPathEvent event,
                            const NavPathResult* result) noexcept;
    // 경로를 바꾸고 HandlePathUpdateEvent한다(받지 않으면 무효 표지).
    void ApplyPathUpdate(NavPath&& path) noexcept;
    // 관찰한 다시 찾기 질의의 시작·끝을 지금 위치로 넣는다(매 Moving Tick).
    void UpdateWatchedPathEnds() noexcept;
    // 목표 Actor 이동을 본다(간격·거리 — 넘으면 다시 찾는다).
    void ObserveGoalActor(double deltaSeconds) noexcept;

    ROCKS_NATIVE() PathFollowingStatus status_ = PathFollowingStatus::Idle;
    ROCKS_NATIVE() AiRequestId currentRequestId_;
    ROCKS_NATIVE() uint32 nextRequestId_ = 1;
    ROCKS_NATIVE() ObjectHandle navMovement_;
    ROCKS_NATIVE() ObjectHandle destinationActor_;
    ROCKS_NATIVE() Vec3d moveOffset_;
    ROCKS_NATIVE() Optional<Vec3d> currentDestination_;
    ROCKS_NATIVE() Optional<Vec3d> originalGoalLocation_;
    ROCKS_NATIVE() Vec3d moveSegmentDirection_;
    ROCKS_NATIVE() NavPath path_;
    ROCKS_NATIVE() bool hasPath_ = false;
    // 경로를 받거나 바꿀 때마다 는다(UE path time stamp — 멈춘 뒤 바뀜 판정).
    ROCKS_NATIVE() uint64 pathUpdateSerial_ = 0;
    ROCKS_NATIVE() uint64 pathSerialWhenPaused_ = 0;
    ROCKS_NATIVE() Vec3d locationWhenPaused_;
    ROCKS_NATIVE() NavQueryFilter filter_;
    ROCKS_NATIVE() bool hasFilter_ = false;
    // 다시 찾기 질의 사본이다(filter는 filter_를 가리킨다).
    ROCKS_NATIVE() NavPathQuery repathQuery_;
    ROCKS_NATIVE() bool hasRepathQuery_ = false;
    ROCKS_NATIVE() NavPathWatchId watchId_ = InvalidNavPathWatchId;
    ROCKS_NATIVE() bool waitingForRepath_ = false;
    // 경로가 죽었고 다시 찾지 못한다(다음 UpdatePathSegment가 InvalidPath로 끝낸다).
    ROCKS_NATIVE() bool pathInvalid_ = false;
    ROCKS_NATIVE() NavPath pendingPath_;
    ROCKS_NATIVE() bool hasPendingPath_ = false;
    ROCKS_NATIVE() bool observingGoal_ = false;
    ROCKS_NATIVE() Vec3d goalLocationAtPath_;
    ROCKS_NATIVE() double goalObservationElapsed_ = 0.0;
    ROCKS_NATIVE() int64 moveSegmentStartIndex_ = 0;
    ROCKS_NATIVE() int64 moveSegmentEndIndex_ = 1;
    ROCKS_NATIVE() NavPolyRef moveSegmentStartRef_ = InvalidNavPolyRef;
    ROCKS_NATIVE() NavPolyRef moveSegmentEndRef_ = InvalidNavPolyRef;
    // 사용자 이동 중인 smart link다(UE CurrentCustomLinkOb).
    ROCKS_NATIVE() ObjectHandle currentCustomLink_;
    // 다음 점 smart link와 사용자 도착 조건 여부 캐시다(UE MoveSegmentCustomLinkOb·
    // bMoveSegmentIsUsingCustomLinkReachCondition).
    ROCKS_NATIVE() ObjectHandle moveSegmentCustomLink_;
    ROCKS_NATIVE() bool moveSegmentUsesCustomReach_ = false;
    ROCKS_NATIVE() double currentAcceptanceRadius_ = 0.0;
    ROCKS_NATIVE() int64 preciseCheckStartIndex_ = NoPathIndex;
    ROCKS_NATIVE() int64 decelerationSegmentIndex_ = NoPathIndex;
    ROCKS_NATIVE() double cachedBrakingDistance_ = DefaultBrakingDistance;
    ROCKS_NATIVE() double cachedBrakingMaxSpeed_ = 0.0;
    ROCKS_NATIVE() Vec3d currentMoveInput_;
    ROCKS_NATIVE() bool decelerating_ = false;
    ROCKS_NATIVE() Array<Vec3d> locationSamples_;
    ROCKS_NATIVE() double lastSampleTime_ = 0.0;
    ROCKS_NATIVE() uint32 nextSampleIndex_ = 0;
    ROCKS_NATIVE() mutable NavLocation currentNavLocation_;
    ROCKS_NATIVE() mutable bool hasNavLocation_ = false;
    ROCKS_NATIVE() ObjectHandle hitPawn_;
    ROCKS_NATIVE() DelegateHandle hitSubscription_;
    ROCKS_NATIVE() PathFollowingPostProcessMove postProcessMove_;
    ROCKS_NATIVE() double acceptanceRadius_ = 0.0;
    ROCKS_NATIVE() double defaultAcceptanceRadius_ = 0.0;
    ROCKS_NATIVE() bool reachTestIncludesAgentRadius_ = true;
    ROCKS_NATIVE() bool reachTestIncludesGoalRadius_ = true;
    ROCKS_NATIVE() bool collidedWithGoal_ = false;
    ROCKS_NATIVE() bool walkingNavLinkStart_ = false;
    ROCKS_NATIVE() bool lastMoveReachedGoal_ = false;
    // 요청마다 정하는 실행 상태다(UE bStopMovementOnFinish — 속성이 아니다).
    ROCKS_NATIVE() bool stopMovementOnFinish_ = true;
    // 이동 자원 잠금이다(UE ResourceLock — 7.6절).
    ROCKS_NATIVE() AiResourceLock resourceLock_;
    // 잠금 로그 문자열이 쓰는 할당기다(생성자 인자).
    ROCKS_NATIVE() Allocator* lockAllocator_ = nullptr;

    ROCKS_PROPERTY(ReadOnly, Notify, Name = "minAgentRadiusPct", Edit, Category = "AI",
                   Help = "Agent radius multiplier of the precise reach test.")
    double minAgentRadiusPct_ = DefaultMinAgentRadiusPct;
    ROCKS_SETTER(AssignMinAgentRadiusPct, minAgentRadiusPct_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "minAgentHalfHeightPct", Edit, Category = "AI",
                   Help = "Agent half height multiplier of the reach tests.")
    double minAgentHalfHeightPct_ = DefaultMinAgentHalfHeightPct;
    ROCKS_SETTER(AssignMinAgentHalfHeightPct, minAgentHalfHeightPct_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "ResetBlockDetectionData",
                   Name = "blockDetectionDistance", Edit, Category = "AI",
                   Help = "Blocked when every sample is within this distance (cm) of their center.")
    double blockDetectionDistance_ = DefaultBlockDetectionDistance;
    ROCKS_SETTER(AssignBlockDetectionDistance, blockDetectionDistance_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "ResetBlockDetectionData",
                   Name = "blockDetectionInterval", Edit, Category = "AI",
                   Help = "Seconds between block detection samples.")
    double blockDetectionInterval_ = DefaultBlockDetectionInterval;
    ROCKS_SETTER(AssignBlockDetectionInterval, blockDetectionInterval_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "ResetBlockDetectionData",
                   Name = "blockDetectionSampleCount", Edit, Category = "AI",
                   Help = "Number of block detection samples (0 disables).")
    uint32 blockDetectionSampleCount_ = DefaultBlockDetectionSampleCount;
    ROCKS_SETTER(AssignBlockDetectionSampleCount, blockDetectionSampleCount_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "ResetBlockDetectionData", Name = "useBlockDetection",
                   Edit, Category = "AI",
                   Help = "Finish the move as Blocked when the agent stops moving.")
    bool useBlockDetection_ = true;
    ROCKS_SETTER(AssignUseBlockDetection, useBlockDetection_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "moveToGoalOnLastSegment", Edit, Category = "AI",
                   Help = "Move to the goal actor itself on the last path segment.")
    bool moveToGoalOnLastSegment_ = true;
    ROCKS_SETTER(AssignMoveToGoalOnLastSegment, moveToGoalOnLastSegment_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "moveToGoalClampedToNavigation", Edit, Category = "AI",
                   Help = "Clamp the goal actor location of the last segment by a navmesh raycast.")
    bool moveToGoalClampedToNavigation_ = false;
    ROCKS_SETTER(AssignMoveToGoalClampedToNavigation, moveToGoalClampedToNavigation_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "pathPointAcceptanceRadius", Edit, Category = "AI",
                   Help = "Acceptance radius (cm) of intermediate path points.")
    double pathPointAcceptanceRadius_ = 0.0;
    ROCKS_SETTER(AssignPathPointAcceptanceRadius, pathPointAcceptanceRadius_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "navLinkAcceptanceRadius", Edit, Category = "AI",
                   Help = "Acceptance radius (cm) of off-mesh link start points.")
    double navLinkAcceptanceRadius_ = 0.0;
    ROCKS_SETTER(AssignNavLinkAcceptanceRadius, navLinkAcceptanceRadius_)
};

} // namespace rocks
