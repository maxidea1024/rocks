#pragma once

#include <Base/Compiler.h>
#include <Gameplay/Ai/CrowdSimulationState.h>
#include <Gameplay/Ai/PathFollowingComponent.h>
#include <World/Navigation/INavCrowdAgent.h>
#include <World/Navigation/NavCrowdAgentId.h>
#include <World/Navigation/NavCrowdAgentParams.h>
#include <World/Navigation/NavCrowdAvoidanceQuality.h>
#include <World/Navigation/NavCrowdFollowerDefaults.h>

namespace rocks {

class NavCrowd;

// crowd가 경로 따라가기·회피를 계산하는 경로 추종 컴포넌트다(UE UCrowdFollowingComponent —
// Docs/Design/EngineRuntime 42.5절). World navigation의 crowd(NavigationSystem::Crowd())에 agent로
// 들어, 경로 통로를 15 다각형 조각으로 crowd에 넘기고 crowd가 준 속도를 이동 컴포넌트에 넣는다.
// 끝 판정(도착·넘어감·막힘)은 이 컴포넌트가 한다. 실효 상태가 Enabled가 아니면 부모
// PathFollowingComponent 그대로 움직인다. crowd agent는 이 컴포넌트가 반사 interface
// INavCrowdAgent를 구현해 맡는다(UE ICrowdAgentInterface) — crowd는 등록부터 해제까지 이
// 컴포넌트의 주소를 쥔다. 등록은 Initialize·SetCrowdSimulationState만 한다(바깥에서
// NavCrowd::RegisterAgent에 직접 넘기지 않는다). 파생이 재정의할 수 있는 hook은
// ApplyCrowdPosition뿐이다.
//
// 등록: Initialize()(소유 코드가 부른다 — Pawn이 소유하면 Pawn 쪽 코드, AI 컨트롤러는 빙의 때)가
// simulationState가 Disabled가 아니면 crowd에 등록한다. Cleanup()·컴포넌트 해제가 등록을 푼다.
// 필드 simulationState는 원하는 상태이고, crowd가 없거나 거부해 crowd 밖이면
// EffectiveSimulationState()가 Disabled다(다음 Initialize가 다시 등록한다).
//
// 경로: crowd가 통로로 따라가므로 경로 찾기 질의에 OnPathfindingQuery(query)를 불러
// skipStringPulling을 켠다(AI 컨트롤러는 스스로 부른다). 그 질의의 filter를 RequestMove에
// 넘기면(AiMoveRequest::filter) crowd도 같은 filter로 통로를 다듬는다.
//
// 사용 예:
//   crowdFollowing.Initialize();                       // Pawn을 움직일 준비(crowd 등록)
//   NavPathQuery query;
//   query.start = feet;
//   query.end = goal;
//   crowdFollowing.OnPathfindingQuery(query);           // 통로만 받는다
//   NavPathResult found = navigation.FindPath(query);
//   crowdFollowing.RequestMove(AiMoveRequest::ToLocation(goal), Move(found.path));
//
// 스레드: World의 게임 스레드 전용이다. crowd hook(Crowd로 시작하는 함수와 Apply·On…)은 엔진
// 단계 CrowdUpdate에서 crowd가 부른다.
ROCKS_CLASS(DisplayName = "Crowd Following", HiddenInPicker)
class ROCKS_GAMEPLAY_API CrowdFollowingComponent : public PathFollowingComponent,
                                                   public INavCrowdAgent {
    ROCKS_GENERATED_BODY()

public:
    // crowd에 한 번에 넘기는 통로 다각형 수다(UE PathPartSize).
    static constexpr int64 CrowdPathPartSize = 15;
    // 다음 조각으로 넘어가는 거리 = agent 반경 × 이 값이다(UE NextPartMultiplier).
    static constexpr double CrowdNextPartRadiusMultiplier = 4.0;
    // 모서리까지 이 거리(cm)를 넘을 때만 구간 방향을 다시 잰다(UE UpdateCachedDirections 10).
    static constexpr double CrowdDirectionMinDistance = 10.0;
    // Moving이 아닐 때 crowd에 알리는 속도 배수다(UE GetCrowdAgentVelocity 0.25).
    static constexpr double CrowdIdleVelocityScale = 0.25;
    // 속도가 있다고 보는 제곱 크기다(UE KINDA_SMALL_NUMBER).
    static constexpr double CrowdVelocitySquaredTolerance = 1.0e-4;

    explicit CrowdFollowingComponent(Allocator& allocator) noexcept;
    ~CrowdFollowingComponent() noexcept override;

    // --- 등록(42.5.4절) ---

    // 부모(이동 연결) 뒤 simulationState가 Disabled가 아니면 crowd에 등록한다(UE Initialize). 이미
    // 등록했으면 그대로다. crowd가 없거나 등록이 거부되면 crowd 밖이고(실효 Disabled) Game·Tryout
    // World면 컴포넌트마다 한 번 Warning이다.
    void Initialize() noexcept override;
    // 부모(연결 풀기·상태 초기화) 뒤 crowd 등록을 푼다(UE Cleanup — 필드 simulationState는
    // 그대로라 다시 Initialize하면 다시 등록한다).
    void Cleanup() noexcept override;

    // 원하는 상태를 바꾼다(UE SetCrowdSimulationState). 같으면 성공. 오류: Idle이 아니면 Busy(값
    // 그대로). Initialize 뒤면 등록 필요가 바뀔 때 등록·해제하고, 같은 등록 안 Enabled ↔
    // ObstacleOnly는 crowd 매개변수를 다시 읽힌다.
    //   (void)crowdFollowing.SetCrowdSimulationState(CrowdSimulationState::ObstacleOnly);
    Result<void> SetCrowdSimulationState(CrowdSimulationState state) noexcept;

    // 원하는 상태(필드)다.
    CrowdSimulationState CrowdSimulation() const noexcept {
        return simulationState_;
    }

    // 실효 상태다: crowd에 넣은 상태가 Disabled이거나 crowd에 들지 못했으면(등록 전·crowd 없음·
    // 거부) Disabled, 아니면 넣은 상태다. 움직이는 동안 undo로 바뀐 원하는 상태는 이동이 끝나야
    // 들어간다.
    CrowdSimulationState EffectiveSimulationState() const noexcept;

    // 실효 상태가 Enabled인지다(UE IsCrowdSimulationEnabled).
    bool IsCrowdSimulationEnabled() const noexcept {
        return EffectiveSimulationState() == CrowdSimulationState::Enabled;
    }

    // crowd에 등록돼 있는지다(거부돼도 등록은 남는다 — NavCrowd::RegisterAgent).
    bool IsCrowdRegistered() const noexcept {
        return crowdAgentId_ != InvalidNavCrowdAgentId;
    }

    // crowd 등록 id다(없으면 InvalidNavCrowdAgentId).
    NavCrowdAgentId CrowdAgentId() const noexcept {
        return crowdAgentId_;
    }

    // crowd 매개변수를 다시 읽힌다(UE UpdateCrowdAgentParams — 필드를 직접 고친 뒤 부른다). 등록이
    // 없으면 아무것도.
    void UpdateCrowdAgentParams() const noexcept;

    // --- 설정(42.5.3절 — updateAgent면 crowd 매개변수 갱신) ---

    void SetCrowdAnticipateTurns(bool enable, bool updateAgent = true) noexcept;
    void SetCrowdObstacleAvoidance(bool enable, bool updateAgent = true) noexcept;
    void SetCrowdSeparation(bool enable, bool updateAgent = true) noexcept;
    void SetCrowdOptimizeVisibility(bool enable, bool updateAgent = true) noexcept;
    void SetCrowdOptimizeTopology(bool enable, bool updateAgent = true) noexcept;
    void SetCrowdSlowdownAtGoal(bool enable, bool updateAgent = true) noexcept;
    void SetCrowdAvoidanceQuality(NavCrowdAvoidanceQuality quality,
                                  bool updateAgent = true) noexcept;
    // 수치 setter다. 오류: 비유한·음수는 InvalidArgument(값 그대로 — UE는 검사하지 않는다).
    Result<void> SetCrowdSeparationWeight(float weight, bool updateAgent = true) noexcept;
    Result<void> SetCrowdCollisionQueryRange(float range, bool updateAgent = true) noexcept;
    Result<void> SetCrowdPathOptimizationRange(float range, bool updateAgent = true) noexcept;
    Result<void> SetCrowdAvoidanceRangeMultiplier(float multiplier,
                                                  bool updateAgent = true) noexcept;
    // 떨어지는 중에도 crowd 속도를 넣는지·속도 방향으로 도는지다(crowd 매개변수가 아니다).
    void SetCrowdAffectFallingVelocity(bool enable) noexcept {
        ChangeField(&CrowdFollowingComponent::AssignAffectFallingVelocity, enable);
    }

    void SetCrowdRotateToVelocity(bool enable) noexcept {
        ChangeField(&CrowdFollowingComponent::AssignRotateToVelocity, enable);
    }

    // 회피 그룹 bit를 연결한 이동의 IRvoAvoidance에 넘긴다(UE SetAvoidanceGroup — 이동이
    // IRvoAvoidance가 아니거나 같으면 아무것도).
    void SetAvoidanceGroup(uint32 groupFlags, bool updateAgent = true) noexcept;
    void SetGroupsToAvoid(uint32 groupFlags, bool updateAgent = true) noexcept;
    void SetGroupsToIgnore(uint32 groupFlags, bool updateAgent = true) noexcept;
    // 연결한 이동의 IRvoAvoidance 회피 그룹이다(없으면 0 — UE GetAvoidanceGroup).
    uint32 AvoidanceGroup() const noexcept;
    uint32 GroupsToAvoid() const noexcept;
    uint32 GroupsToIgnore() const noexcept;

    // 조향(회피·분리·앞서 꺾기·위상 최적화)을 멈추고 경로만 따라간다(UE SuspendCrowdSteering).
    void SuspendCrowdSteering(bool suspend) noexcept;

    bool IsCrowdSteeringSuspended() const noexcept {
        return suspendCrowdSteering_;
    }

    bool CrowdAnticipateTurns() const noexcept {
        return anticipateTurns_;
    }

    bool CrowdObstacleAvoidance() const noexcept {
        return obstacleAvoidance_;
    }

    bool CrowdSeparation() const noexcept {
        return separation_;
    }

    bool CrowdOptimizeVisibility() const noexcept {
        return optimizeVisibility_;
    }

    bool CrowdOptimizeTopology() const noexcept {
        return optimizeTopology_;
    }

    bool CrowdSlowdownAtGoal() const noexcept {
        return slowdownAtGoal_;
    }

    bool CrowdAffectFallingVelocity() const noexcept {
        return affectFallingVelocity_;
    }

    bool CrowdRotateToVelocity() const noexcept {
        return rotateToVelocity_;
    }

    bool CrowdReplanOnResume() const noexcept {
        return replanOnResume_;
    }

    void SetCrowdReplanOnResume(bool replan) noexcept {
        ChangeField(&CrowdFollowingComponent::AssignReplanOnResume, replan);
    }

    float CrowdSeparationWeight() const noexcept {
        return separationWeight_;
    }

    float CrowdCollisionQueryRange() const noexcept {
        return collisionQueryRange_;
    }

    float CrowdPathOptimizationRange() const noexcept {
        return pathOptimizationRange_;
    }

    NavCrowdAvoidanceQuality CrowdAvoidanceQuality() const noexcept {
        return avoidanceQuality_;
    }

    float CrowdAvoidanceRangeMultiplier() const noexcept {
        return avoidanceRangeMultiplier_;
    }

    // --- 실행 상태 읽기(시험·진단) ---

    // crowd 이동 방향이다(UE CrowdAgentMoveDirection — 속도 방향 또는 경로 방향, 정하기 전 0).
    const Vec3d& CrowdAgentMoveDirection() const noexcept {
        return crowdMoveDirection_;
    }

    // 지금 조각이 경로 끝 조각인지다(UE bFinalPathPart).
    bool IsFinalPathPart() const noexcept {
        return finalPathPart_;
    }

    // 지금 조각 시작·마지막으로 지난 통로 다각형 번호다(UE PathStartIndex·LastPathPolyIndex).
    int64 PathPartStartIndex() const noexcept {
        return pathStartIndex_;
    }

    int64 LastPathPolyIndex() const noexcept {
        return lastPathPolyIndex_;
    }

    // 직선 경로라 crowd에 방향만 주는 중인지다(UE bUpdateDirectMoveVelocity).
    bool IsUpdatingDirectMoveVelocity() const noexcept {
        return updateDirectMoveVelocity_;
    }

    // --- crowd agent hook(42.5.4절 — INavCrowdAgent 구현, UE ICrowdAgentInterface) ---

    // 이동의 발 위치다(이동 연결이 없으면 0).
    Vec3d CrowdLocation() const noexcept final;
    // 이동 속도 × (Moving이면 1, 아니면 0.25)다.
    Vec3d CrowdVelocity() const noexcept final;
    // 이동이 움직이는 SceneComponent의 경계 원기둥이다(없으면 그대로 — UE와 같다).
    void CrowdCollision(float& radius, float& halfHeight) const noexcept final;
    // 이동 최대 속력이다(이동 연결이 없으면 0).
    float CrowdMaxSpeed() const noexcept final;
    // 회피 그룹 bit다(AvoidanceGroup·GroupsToAvoid·GroupsToIgnore와 같다).
    uint32 CrowdAvoidanceGroup() const noexcept final;
    uint32 CrowdGroupsToAvoid() const noexcept final;
    uint32 CrowdGroupsToIgnore() const noexcept final;
    // 필드 값으로 만든 crowd 매개변수다(UE UCrowdManager::GetAgentParams의 컴포넌트 칸).
    NavCrowdAgentParams CrowdParams() const noexcept final;
    // 마지막 조각이고 직접 속도가 아니며 부분 경로가 아니고 목표 Actor가 있으면 그 위치를 goal에
    // 쓰고 참이다(UE ShouldTrackMovingGoal).
    bool CrowdTrackMovingGoal(Vec3d& goal) const noexcept final;
    // crowd가 계산한 속도를 이동에 넣는다(UE ApplyCrowdAgentVelocity).
    void ApplyCrowdVelocity(const Vec3d& velocity, const Vec3d& nextCorner, bool traversingLink,
                            bool nearEndOfPath) noexcept final;
    // 충돌 해소가 옮긴 위치다(기본 아무것도 — UE ApplyCrowdAgentPosition, 파생이 재정의한다).
    void ApplyCrowdPosition(const Vec3d& position) noexcept override;
    // 통로 첫 다각형이 바뀌었다(UE OnNavNodeChanged).
    void OnCrowdPolyChanged(NavPolyRef newPoly, NavPolyRef previousPoly,
                            int32 corridorCount) noexcept final;
    // smart link를 지나기 시작했다 — StartUsingCustomLink 뒤 지금 link가 그것이면 참(사용자 이동).
    bool OnCrowdCustomLinkStarted(ObjectHandle link, const Vec3d& end) noexcept final;
    // 움직이는 목표를 따라 crowd 목표가 옮았다(UE UpdateDestinationForMovingGoal).
    void OnCrowdMovingGoalUpdated(const Vec3d& goal) noexcept final;
    // crowd가 다시 만들어져 이동 요청이 없다 — 이동 중이면 지금 조각을 다시 건다.
    void OnCrowdReset() noexcept final;
    // crowd가 받지 못했다 — 실효 Disabled(다음 crowd 다시 만들기의 OnCrowdReset까지). 진행 중
    // 이동은 다음 경로 추종 Tick에 Aborted·InvalidPath로 끝난다(Warning — crowd Tick 안에서 게임
    // hook을 부르지 않는다).
    void OnCrowdRejected() noexcept final;

    // --- 경로 추종 재정의(42.5.5절 — 실효 Enabled가 아니면 부모 그대로) ---

    void AbortMove(ObjectHandle instigator, uint16 flags, AiRequestId id = AiRequestId::Current(),
                   PathFollowingVelocityMode velocityMode =
                       PathFollowingVelocityMode::Reset) noexcept override;
    void PauseMove(AiRequestId id = AiRequestId::Current(),
                   PathFollowingVelocityMode velocityMode =
                       PathFollowingVelocityMode::Reset) noexcept override;
    void ResumeMove(AiRequestId id = AiRequestId::Current()) noexcept override;
    bool IsOnPath() const noexcept override;
    Optional<Vec3d> MoveFocus(bool allowStrafe) const noexcept override;
    // Enabled면 skipStringPulling을 켠다(crowd가 통로를 조각으로 나눈다 — UE).
    void OnPathfindingQuery(NavPathQuery& query) noexcept override;
    bool IsFollowingNavLink() const noexcept override;
    void OnLanded() noexcept override;
    void FinishUsingCustomLink(ObjectHandle link) noexcept override;

protected:
    void OnPathFinished(const PathFollowingResult& result) noexcept override;
    void OnPathUpdated() noexcept override;
    void UpdatePathSegment() noexcept override;
    void FollowPathSegment(double deltaSeconds) noexcept override;
    void Reset() noexcept override;
    int64 DetermineStartingPathPoint(const NavPath* considered) const noexcept override;
    void SetMoveSegment(int64 start) noexcept override;
    bool ShouldCheckPathOnResume() const noexcept override;

    void OnUnregister() noexcept override;

    // 편집한 상태와 설정을 crowd에 넣는다.
    void ApplyEditEffects(uint16 effects) noexcept override;

#if ROCKS_WITH_EDITOR_DATA
    // 움직이는 동안에는 crowd 상태를 바꿀 수 없다(실행 중 API와 같다).
    bool CanEditField(const EditQuery& query) const noexcept override;
    Result<void> SettleEditedField(Guid field) noexcept override;
#endif

private:
    // 설정 필드를 바꾸고 updateAgent면 crowd 매개변수를 다시 읽힌다(같으면 아무것도). 수치는
    // 비유한·음수면 InvalidArgument(값 그대로)다.
    template <typename Value>
    void ApplyCrowdSetting(Result<void> (CrowdFollowingComponent::*assign)(Value) noexcept,
                           Value current, Value value, bool updateAgent) noexcept {
        // UE SetCrowd…(CFC:93–170): 바뀔 때만 값을 넣고 updateAgent면 crowd 매개변수를 다시 읽힌다.
        if (current != value) {
            ChangeFieldNow(EditEffect::Rebuild, assign, value);
            if (updateAgent) {
                UpdateCrowdAgentParams();
            }
        }
    }

    Result<void> ApplyCrowdSetting(Result<void> (CrowdFollowingComponent::*assign)(float) noexcept,
                                   float current, float value, bool updateAgent) noexcept;
    // crowd가 읽는 필드의 Apply다. 등록과 매개변수 읽기는 crowd를 부르므로 미룬다.
    void OnCrowdFieldAssigned() noexcept;
    // 원하는 상태에 맞게 등록하거나 빼고, 등록이 그대로면 매개변수를 다시 읽힌다.
    void RefreshCrowdRegistration() noexcept;
    // 파괴 요청 뒤라 crowd hook을 무시하는지다.
    bool IsCrowdHookIgnored() const noexcept;
    // crowd에 등록한다(실패·거부는 실효 Disabled와 Warning).
    void RegisterCrowdAgent() noexcept;
    // crowd 등록을 푼다(없으면 아무것도).
    void UnregisterCrowdAgent() noexcept;
    // World navigation의 crowd다(없으면 null).
    NavCrowd* CurrentCrowd() const noexcept;
    // crowd가 없어 crowd 밖이 됐다고 알린다(Game·Tryout World, 컴포넌트마다 한 번).
    void WarnCrowdUnavailable() noexcept;
    // 다음 조각으로 넘어간다(UE SwitchToNextPathPart).
    void SwitchToNextPathPart() noexcept;
    // crowd 넘기기 실패가 잠깐의 대기인지다(crowd 다시 만들기 중 — OnCrowdReset이 다시 건다, 옛
    // navmesh 빌드 경로를 관찰 중 — 다시 찾은 경로가 다시 건다).
    bool IsCrowdHandOffDeferred(const NavCrowd& crowd) const noexcept;
    // 조각 목적지 질의·crowd 넘기기가 실패했다 — 다시 찾기 대기면 그대로, 아니면 InvalidPath.
    void FailCrowdSegment() noexcept;
    // 구간·crowd 이동 방향을 다시 잰다(UE UpdateCachedDirections).
    void UpdateCachedDirections(const Vec3d& velocity, const Vec3d& nextCorner,
                                bool traversingLink) noexcept;
    // 직접 속도 목표 위치다(목표 Actor 위치, 없으면 지금 목적지 — UE FollowPathSegment).
    Vec3d DirectMoveTarget() const noexcept;
    // 연결한 이동이 떨어지는 중인지다(연결이 없으면 거짓).
    bool IsMovementFalling() const noexcept;

    ROCKS_NATIVE() NavCrowdAgentId crowdAgentId_ = InvalidNavCrowdAgentId;
    // crowd가 받지 못했다(OnCrowdRejected ~ OnCrowdReset).
    ROCKS_NATIVE() bool crowdRejected_ = false;
    // Initialize ~ Cleanup(SetCrowdSimulationState가 등록을 바꿀지 정한다).
    ROCKS_NATIVE() bool crowdInitialized_ = false;
    // crowd에 넣은 상태다. 움직이는 동안의 undo는 이동이 끝날 때까지 simulationState만 바꾼다.
    ROCKS_NATIVE() CrowdSimulationState crowdState_ = CrowdSimulationState::Enabled;
    ROCKS_NATIVE() bool crowdUnavailableWarned_ = false;
    ROCKS_NATIVE() bool uninitializedMoveWarned_ = false;
    // 진행 중 이동이 거부됐다 — 다음 경로 추종 Tick이 끝낸다.
    ROCKS_NATIVE() bool rejectedMovePending_ = false;
    ROCKS_NATIVE() bool suspendCrowdSteering_ = false;
    ROCKS_NATIVE() bool finalPathPart_ = false;
    ROCKS_NATIVE() bool canCheckMovingTooFar_ = true;
    ROCKS_NATIVE() bool checkMovementAngle_ = false;
    ROCKS_NATIVE() bool updateDirectMoveVelocity_ = false;
    ROCKS_NATIVE() bool traversingLink_ = false;
    ROCKS_NATIVE() int64 pathStartIndex_ = 0;
    ROCKS_NATIVE() int64 lastPathPolyIndex_ = 0;
    ROCKS_NATIVE() Vec3d crowdMoveDirection_;

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnCrowdFieldAssigned", Name = "simulationState", Edit,
                   Category = "Crowd",
                   Help = "Desired crowd simulation state (applied by Initialize).")
    CrowdSimulationState simulationState_ = CrowdSimulationState::Enabled;
    ROCKS_SETTER(AssignSimulationState, simulationState_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "affectFallingVelocity", Edit, Category = "Crowd",
                   Help = "Apply crowd velocity while the movement is falling.")
    bool affectFallingVelocity_ = false;
    ROCKS_SETTER(AssignAffectFallingVelocity, affectFallingVelocity_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "rotateToVelocity", Edit, Category = "Crowd",
                   Help = "Face the crowd velocity instead of the path direction.")
    bool rotateToVelocity_ = true;
    ROCKS_SETTER(AssignRotateToVelocity, rotateToVelocity_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "replanOnResume", Edit, Category = "Crowd",
                   Help = "Replan the crowd path when resuming after moving during a pause.")
    bool replanOnResume_ = true;
    ROCKS_SETTER(AssignReplanOnResume, replanOnResume_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnCrowdFieldAssigned", Name = "anticipateTurns", Edit,
                   Category = "Crowd", Help = "Start turning before path corners.")
    bool anticipateTurns_ = false;
    ROCKS_SETTER(AssignAnticipateTurns, anticipateTurns_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnCrowdFieldAssigned", Name = "obstacleAvoidance",
                   Edit, Category = "Crowd",
                   Help = "Avoid other agents and walls by velocity sampling.")
    bool obstacleAvoidance_ = true;
    ROCKS_SETTER(AssignObstacleAvoidance, obstacleAvoidance_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnCrowdFieldAssigned", Name = "separation", Edit,
                   Category = "Crowd", Help = "Keep distance from nearby agents.")
    bool separation_ = false;
    ROCKS_SETTER(AssignSeparation, separation_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnCrowdFieldAssigned", Name = "optimizeVisibility",
                   Edit, Category = "Crowd",
                   Help = "Shorten the path corridor to visible polygons.")
    bool optimizeVisibility_ = true;
    ROCKS_SETTER(AssignOptimizeVisibility, optimizeVisibility_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnCrowdFieldAssigned", Name = "optimizeTopology",
                   Edit, Category = "Crowd",
                   Help = "Refine the path corridor with short local searches.")
    bool optimizeTopology_ = true;
    ROCKS_SETTER(AssignOptimizeTopology, optimizeTopology_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnCrowdFieldAssigned", Name = "slowdownAtGoal", Edit,
                   Category = "Crowd", Help = "Slow down when approaching the goal.")
    bool slowdownAtGoal_ = true;
    ROCKS_SETTER(AssignSlowdownAtGoal, slowdownAtGoal_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnCrowdFieldAssigned", Name = "separationWeight",
                   Edit, Category = "Crowd", Help = "Weight of the separation steering.")
    float separationWeight_ = NavCrowdFollowerDefaults::SeparationWeight;
    ROCKS_SETTER(AssignSeparationWeight, separationWeight_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnCrowdFieldAssigned", Name = "collisionQueryRange",
                   Edit, Category = "Crowd", Help = "Radius (cm) that gathers neighbors and walls.")
    float collisionQueryRange_ = NavCrowdFollowerDefaults::CollisionQueryRange;
    ROCKS_SETTER(AssignCollisionQueryRange, collisionQueryRange_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnCrowdFieldAssigned", Name = "pathOptimizationRange",
                   Edit, Category = "Crowd",
                   Help = "Distance (cm) of the visibility path optimization.")
    float pathOptimizationRange_ = NavCrowdFollowerDefaults::PathOptimizationRange;
    ROCKS_SETTER(AssignPathOptimizationRange, pathOptimizationRange_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnCrowdFieldAssigned", Name = "avoidanceQuality",
                   Edit, Category = "Crowd", Help = "Avoidance sampling configuration.")
    NavCrowdAvoidanceQuality avoidanceQuality_ = NavCrowdFollowerDefaults::AvoidanceQuality;
    ROCKS_SETTER(AssignAvoidanceQuality, avoidanceQuality_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnCrowdFieldAssigned",
                   Name = "avoidanceRangeMultiplier", Edit, Category = "Crowd",
                   Help = "Multiplier of the avoidance sampling range.")
    float avoidanceRangeMultiplier_ = NavCrowdFollowerDefaults::AvoidanceRangeMultiplier;
    ROCKS_SETTER(AssignAvoidanceRangeMultiplier, avoidanceRangeMultiplier_)
};

} // namespace rocks
