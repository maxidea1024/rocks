#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Rotator.h>
#include <Core/Delegate.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <GameplayTasks/GameplayResourceSet.h>
#include <GameplayTasks/GameplayTask.h>
#include <GameplayTasks/GameplayTaskResourceId.h>
#include <GameplayTasks/IGameplayTaskOwner.h>
#include <Gameplay/Ai/AiFocusPriority.h>
#include <Gameplay/Ai/GenericTeamId.h>
#include <Gameplay/Ai/IAiPerceptionListener.h>
#include <Gameplay/Ai/IGenericTeamAgent.h>
#include <Gameplay/Ai/AiRequestId.h>
#include <Gameplay/Ai/PathFollowingComponent.h>
#include <Gameplay/Ai/PathFollowingResult.h>
#include <Gameplay/Ai/PathFollowingTypes.h>
#include <Gameplay/Controller.h>
#include <Meta/Annotations.h>
#include <Object/Event.h>

namespace rocks {

class AiBlackboardBase;

// AI가 조종하는 Controller다(UE AAIController — Docs/Design/EngineRuntime 20.7·39.3절). 기본은
// PlayerState를 만들지 않는다(파생 생성자에서 wantsPlayerState를 켤 수 있다). 경로 추종
// 컴포넌트(pathFollowing)를 subobject로 가지고, 판단 컴포넌트(BrainComponent)가 있으면 Possess·
// UnPossess 때 시작·정리한다. 매 Tick focus(우선순위 칸 — 높은 칸 먼저)를 바라보게 control
// rotation을 정하고 Pawn을 돌린다(Pawn의 useControllerRotation* 규칙 — FaceRotation). gameplay
// task owner다(Docs/Design/AiRuntime 7.6절): Possess가 Pawn의 GameplayTasksComponent를 찾거나
// 붙이고, 그 component가 Logic 자원을 주장하면 brain을 잠근다.
//
// 사용 예:
//   world.With<AiController>(ai, [&](AiController& value) noexcept {
//       (void)value.SetFocus(target);                // Gameplay 칸
//       value.StopMovement();                        // 진행 중 이동을 끝낸다
//   });
//
// 스레드: World의 게임 스레드 전용이다. 객체 포인터는 World::With 범위에서만 쓴다.
ROCKS_CLASS(WorldOnly)
class ROCKS_GAMEPLAY_API AiController : public Controller,
                                        public IGameplayTaskOwner,
                                        public IAiPerceptionListener,
                                        public IGenericTeamAgent {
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

    // --- 시야·perception·team(Docs/Design/AiRuntime 9.4·9.6·9.2절) ---

    // Controller::LineOfSightTo에 머리 trace를 alternateChecks·losFlag로 번갈아 하고,
    // skipExtraLosChecks가 거짓이면 옆 두 점을 더 본다(UE AAIController::LineOfSightTo).
    bool LineOfSightTo(ObjectHandle other, Optional<Vec3d> viewPoint = {},
                       bool alternateChecks = false) const noexcept override;

    // perception component다(UE GetAIPerceptionComponent — 없으면 null). perception component가
    // 깨어날 때 자기를 건다.
    ObjectHandle PerceptionComponent() const noexcept override {
        return perceptionComponent_;
    }

    // perception component를 건다(UE SetPerceptionComponent). 이미 다른 것이 있으면 Warning 뒤
    // 바꾼다.
    void SetPerceptionComponent(ObjectHandle component) noexcept;

    // perception이 갱신한 Actor들이다(UE ActorsPerceptionUpdated — 기본은 아무것도 하지 않는다).
    // perception component가 자극을 처리한 뒤 그 component의 Borrow 안에서 부른다.
    virtual void ActorsPerceptionUpdated(Span<const ObjectHandle> updatedActors) noexcept {
        (void)updatedActors;
    }

    // team이다(UE TeamID — 기본 NoTeam). 바꿔도 perception에 알리지 않는다(UE도 같다).
    GenericTeamId TeamId() const noexcept override {
        return teamId_;
    }

    void SetTeamId(GenericTeamId team) noexcept override {
        teamId_ = team;
    }

    // --- brain(UE BrainComponent) ---

    // 판단 컴포넌트다(없으면 null). OnFrameworkPostAwake에서 비었으면 소유 Component 중 첫
    // BrainComponent를 쓴다(UE FindComponentByClass).
    ObjectHandle Brain() const noexcept {
        return brain_;
    }

    // 오류: null이 아니고 이 Controller가 가진 BrainComponent가 아니면 InvalidArgument.
    Result<void> SetBrain(ObjectHandle brain) noexcept;

    // --- blackboard(UE Blackboard — Docs/Design/AiRuntime 6.7절) ---

    // 쓰는 blackboard다(없으면 null). OnFrameworkPostAwake에서 비었으면 소유 Component 중 첫
    // AiBlackboardBase를 쓴다(UE PostInitializeComponents의 FindComponentByClass). Ai 함수
    // UseBlackboard·RunBehaviorTree가 바꾼다. Pawn이 바뀌면 blackboard에 에셋이 있을 때 SelfActor
    // key에 새 Pawn을 넣는다(UE SetPawn).
    ObjectHandle Blackboard() const noexcept {
        return blackboard_;
    }

    // 오류: null이거나 이 Controller가 가진 AiBlackboardBase가 아니면 InvalidArgument(그대로).
    Result<void> SetBlackboard(ObjectHandle blackboard) noexcept;

    // blackboard를 에셋으로 초기화했다(UE OnUsingBlackBoard — Ai InitializeBlackboard가 부른다).
    // 기본은 아무것도 하지 않는다.
    virtual void OnUsingBlackboard(ObjectHandle blackboard) noexcept {
        (void)blackboard;
    }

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

    // --- 이동 요청(UE AIC:592–930 — 39.5절) ---

    // goal Actor로 간다(UE MoveToActor): 진행 중 이동을 ForcedScript | NewRequest로 끝내고(속도
    // 유지) 요청을 채워 MoveTo. stopOnOverlap은 도착 판정에 agent 반경을 넣는지다. filter가
    // null이면 DefaultNavigationFilter. 마지막 구간에서 goal을 따라가고 goal이 100 cm 넘게 움직이면
    // 다시 찾는다. 예: const PathFollowingRequestResult moved = ai.MoveToActor(target, 50.0);
    PathFollowingRequestResult
    MoveToActor(ObjectHandle goal, double acceptanceRadius = AiMoveRequest::DefaultAcceptanceRadius,
                bool stopOnOverlap = true, bool usePathfinding = true, bool canStrafe = true,
                const NavQueryFilter* filter = nullptr, bool allowPartialPath = true) noexcept;
    // dest로 간다(UE MoveToLocation — 규칙은 MoveToActor와 같다). projectDestination이면 dest를
    // navmesh에 투영한다(실패하면 Failed).
    PathFollowingRequestResult
    MoveToLocation(const Vec3d& dest,
                   double acceptanceRadius = AiMoveRequest::DefaultAcceptanceRadius,
                   bool stopOnOverlap = true, bool usePathfinding = true,
                   bool projectDestination = false, bool canStrafe = true,
                   const NavQueryFilter* filter = nullptr, bool allowPartialPath = true) noexcept;

    // 이동 요청을 처리한다(UE MoveTo — 39.5절 차례). 무효 요청(목표 Actor 사라짐·목표 없음)은
    // Error 로그와 Failed(id 없음). 이미 도착이면 Success 즉시 끝내기·AlreadyAtGoal. 경로를 찾아
    // 경로 추종에 넘기면 RequestSuccessful(allowStrafe = canStrafe, outPath에 사본). 그 밖의 실패는
    // Invalid 즉시 끝내기의 id와 Failed다. 끝 알림(moveCompleted)은 그 안에서 새 MoveTo를 불러도
    // 된다.
    virtual PathFollowingRequestResult MoveTo(const AiMoveRequest& request,
                                              NavPath* outPath = nullptr) noexcept;

    // 경로 찾기 질의를 만든다(UE BuildPathfindingQuery): 끝은 위치 요청이면 그 위치, Actor 요청이면
    // Pawn 목표의 nav agent 위치를 목표 회전으로 MoveGoalOffset만큼(아니면 Actor 위치). filter·부분
    // 경로·끝 navmesh 요구, applyCostLimitFromHeuristic이면 비용 상한. 끝에 경로 추종
    // OnPathfindingQuery hook. World NavigationSystem이 없으면 Warning 뒤 거짓.
    virtual bool BuildPathfindingQuery(const AiMoveRequest& request, const Vec3d& start,
                                       NavPathQuery& out) const noexcept;

    // 요청 경로를 찾는다(UE FindPathForMoveRequest): usePathfinding이면 FindPath(Error 결과는 Error
    // 로그), 아니면 직선 경로 {시작, 끝}(통로 빈). 점이 둘 이상인 경로를 out에 두면 참이다.
    virtual bool FindPathForMoveRequest(const AiMoveRequest& request, const NavPathQuery& query,
                                        NavPath& out) const noexcept;

    // current의 currentPathIndex부터 마지막 앞까지의 점(과 그 통로)을 inOut 앞에 넣는다(UE
    // MergePaths). current 마지막 점과 inOut 첫 점이 같아야 한다(아니거나 점이 둘 미만이면 Error
    // 뒤 그대로). 할당 실패는 Warning 뒤 그대로다.
    void MergePaths(const NavPath& current, int64 currentPathIndex, NavPath& inOut) const noexcept;

    // MoveToActor·MoveToLocation의 filter 인자가 없을 때 쓰는 filter다(UE
    // DefaultNavigationFilterClass — 없으면 null). 다음 설정까지 유효하다.
    const NavQueryFilter* DefaultNavigationFilter() const noexcept {
        return hasDefaultNavigationFilter_ ? &defaultNavigationFilter_ : nullptr;
    }

    // filter의 사본을 둔다(null은 지운다). 오류: OutOfMemory(앞 값 그대로).
    Result<void> SetDefaultNavigationFilter(const NavQueryFilter* filter) noexcept;

    // 이 AI의 blackboard가 otherBlackboard(다른 AI의 blackboard)와 동기 key를 나눌지다(UE
    // ShouldSyncBlackboardWith — Docs/Design/AiRuntime 2.5·2.6절, AID10). 기본은 UE처럼 자기
    // blackboard와 상대가 모두 에셋이 있고 서로 관련됐을 때(UE UBlackboardData::IsRelatedTo — 같은
    // 에셋, 한쪽이 다른 쪽 부모 사슬, 부모끼리 관련)만 참이다. 팀이 다르면 나누지 않는 식으로
    // 파생이 덮어쓴다.
    virtual bool ShouldSyncBlackboardWith(const AiBlackboardBase& otherBlackboard) const noexcept;

    // --- gameplay task(UE IGameplayTaskOwnerInterface — Docs/Design/AiRuntime 7.6절) ---

    // Pawn의 GameplayTasksComponent다(UE GetGameplayTasksComponent — OnPossess가 찾거나 붙이고
    // OnUnPossess가 비운다, 없으면 null).
    ObjectHandle TasksComponent() const noexcept {
        return gameplayTasks_;
    }

    // 캐시 component다.
    ObjectHandle GameplayTasksComponentFor(const GameplayTask& task) const noexcept override {
        (void)task;
        return gameplayTasks_;
    }

    // 이 Controller다.
    ObjectHandle GameplayTaskOwnerActor(const GameplayTask* task) const noexcept override {
        (void)task;
        return Handle();
    }

    // 조종하는 Pawn이다(없으면 null).
    ObjectHandle GameplayTaskAvatarActor(const GameplayTask* task) const noexcept override {
        (void)task;
        return PawnHandle();
    }

    // GameplayTaskPriority::Default − 1(126)이다(UE — 자율 AI task보다 한 칸 아래).
    uint8 GameplayTaskDefaultPriority() const noexcept override {
        return GameplayTaskPriority::Default - 1;
    }

    // id 자원을 스크립트로 주장한다(UE ClaimTaskResource): 캐시 component가 있고 아직 주장하지
    // 않았으면 Info "ClaimTaskResource {Id}" 뒤 AiTaskPriority::High의 GameplayTaskClaimResource를
    // 대기열에 넣는다. 만들지 못하면 Warning이다. 예: ai.ClaimTaskResource(AiResourceLogic);
    void ClaimTaskResource(GameplayTaskResourceId id) noexcept;
    // 스크립트 주장을 푼다(UE UnclaimTaskResource): 주장했으면 Info "UnclaimTaskResource {Id}" 뒤
    // 그 주장 task를 끝낸다. task가 이미 없으면 Warning이다.
    void UnclaimTaskResource(GameplayTaskResourceId id) noexcept;

    // ClaimTaskResource로 주장한 자원이다(UE ScriptClaimedResources).
    GameplayResourceSet ScriptClaimedResources() const noexcept {
        return scriptClaimedResources_;
    }

    // 캐시 component의 주장 자원이 바뀌었다(UE OnGameplayTaskResourcesClaimed): brain이 있으면 새로
    // Logic을 주장했을 때 LockResource(Logic), 아니고 Logic이 풀렸으면 ClearResourceLock(Logic).
    virtual void OnGameplayTaskResourcesClaimed(GameplayResourceSet newlyClaimed,
                                                GameplayResourceSet freshlyReleased) noexcept;

    // 이동 요청이 끝났다(UE ReceiveMoveCompleted — OnMoveCompleted hook 앞).
    ROCKS_PROPERTY(Category = "AI", Params = "requestId,result")
    Event<AiRequestId, PathFollowingResultCode> moveCompleted;

    ROCKS_PROPERTY(Subobject) ObjectRef<PathFollowingComponent> pathFollowing;

    // LineOfSightTo가 머리·옆 trace를 번갈아 고르는 표지다(UE bLOSflag — UE도 바꾸는 코드가 없다).
    ROCKS_PROPERTY()
    bool losFlag = false;
    // LineOfSightTo가 대상 옆 점을 보지 않는다(UE bSkipExtraLOSChecks — 기본 참).
    ROCKS_PROPERTY(Edit, Category = "AI",
                   Help = "Skip the extra line of sight traces to the sides of the target.")
    bool skipExtraLosChecks = true;

protected:
    // 재생성 뒤 반사 밖 native handle을 새 객체로 옮긴다(Docs/Design/EngineRuntime 41장).
    uint32 RemapRegenerationHandles(ActorRegenerationRemap remap, void* user) noexcept override;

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
    // 경로 추종에 새 Pawn을 알리고(UE OnNewPawn 구독 — PFC:659), blackboard에 에셋이 있으면
    // SelfActor를 새 Pawn으로 한다(UE SetPawn). 재정의는 AiController::OnNewPawn을 불러야 한다.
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
    // Pawn의 nav agent 위치, Pawn이 없으면 Controller 위치다(UE AController::GetNavAgentLocation).
    Vec3d MoveAgentLocation() const noexcept;
    // 경로 추종 이동 연결의 agent 속성이다(UE GetNavAgentPropertiesRef — 없으면 기본).
    NavAgentProperties MoveAgentProperties() const noexcept;
    // 경로 추종 이동 요청 앞에 진행 중 이동을 끝낸다(UE MoveToActor·MoveToLocation 머리).
    void AbortMoveForNewRequest() noexcept;

    // 경로 추종 requestFinished 구독이 부른다: moveCompleted → OnMoveCompleted(AIC:985–989).
    void HandleMoveFinished(AiRequestId requestId, const PathFollowingResult& result) noexcept;

    // Possess가 Pawn의 GameplayTasksComponent를 찾거나 붙이고 주장 Event를 구독한다(UE OnPossess
    // AIC:514–529).
    void AttachGameplayTasks(ObjectHandle pawn) noexcept;
    // 주장 Event 구독을 풀고 캐시를 비운다(UE OnUnPossess AIC:566–571).
    void DetachGameplayTasks() noexcept;

    ROCKS_NATIVE() Array<FocusItem> focus_;
    ROCKS_NATIVE() ObjectHandle brain_;
    ROCKS_NATIVE() ObjectHandle blackboard_;
    // perception component다(UE PerceptionComponent).
    ROCKS_NATIVE() ObjectHandle perceptionComponent_;
    // team이다(UE TeamID).
    ROCKS_NATIVE() GenericTeamId teamId_;
    // 이동 요청의 경로·filter 사본이 쓰는 할당기다(생성자 인자).
    ROCKS_NATIVE() Allocator* moveAllocator_ = nullptr;
    ROCKS_NATIVE() NavQueryFilter defaultNavigationFilter_;
    ROCKS_NATIVE() bool hasDefaultNavigationFilter_ = false;
    // Pawn의 GameplayTasksComponent다(UE CachedGameplayTasksComponent).
    ROCKS_NATIVE() ObjectHandle gameplayTasks_;
    // gameplayTasks_의 claimedResourcesChanged 구독이다(비었으면 구독하지 않음).
    ROCKS_NATIVE() DelegateHandle claimedSubscription_;
    ROCKS_NATIVE() GameplayResourceSet scriptClaimedResources_;
    // ClaimTaskResource가 만든 주장 task다(자원 id 칸 — UE는 클래스 이름 instance로 찾는다).
    ROCKS_NATIVE() WeakPtr<GameplayTask> claimTasks_[GameplayTaskResourceId::MaxResources];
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
