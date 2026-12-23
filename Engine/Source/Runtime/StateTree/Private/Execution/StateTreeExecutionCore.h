#pragma once

#include "StateTreeCopyBatchResult.h"
#include "StateTreeDebugPhaseScope.h"
#include "StateTreeEventCandidates.h"
#include "StateTreeRequestedTransition.h"
#include "StateTreeSelectedParameters.h"
#include "StateTreeSelectionResult.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <Object/PropertyBag.h>
#include <StateTree/Debugger/StateTreeDebugEnabled.h>
#include <StateTree/Debugger/StateTreeDebugEvent.h>
#include <StateTree/Execution/StateTreeExecutionContext.h>
#include <StateTree/Execution/StateTreeExecutionState.h>
#include <StateTree/Execution/StateTreeSharedEvent.h>
#include <StateTree/Execution/StateTreeTasksCompletionStatus.h>
#include <StateTree/Execution/StateTreeTransitionResult.h>
#include <StateTree/StateTreeInstanceData.h>
#include <StateTree/StateTreeTemplate.h>

namespace rocks {

// TryFollowTransitions 따라가기 사슬의 깊이 상한이다(SRD33 — 서로 다른 follow 상태가 이어지는
// 선택 재귀의 stack을 묶는다).
inline constexpr uint32 StateTreeMaxFollowDepth = 16;

class StateTreeDebugObserver;
class StateTreeRuntimeCondition;
class StateTreeRuntimeConsideration;
class StateTreeRuntimeEvaluator;
class StateTreeRuntimePropertyFunction;
class StateTreeRuntimeTask;

// 실행기 본체다(UE FStateTreeExecutionContext의 실행 몫 — Docs/Design/StateTree 4장). 공개 문맥
// 호출 하나(Start·Stop·Tick)가 만들고 버린다. 실행 상태는 instance data에만 있고 이 객체는 한
// 호출 안의 전환 요청만 가진다. 구현은 기능별 파일이다(Core·Select·Trees·Utility·EnterExit·
// TickTasks·Transitions·Conditions·Events·Delays·Delegates).
class StateTreeExecutionCore {
public:
    // context의 data가 template을 가진 뒤에만 만든다.
    explicit StateTreeExecutionCore(StateTreeExecutionContext& context) noexcept;

    StateTreeRunStatus Start(const StateTreeStartParameters& parameters) noexcept;
    StateTreeRunStatus Stop(StateTreeRunStatus completion) noexcept;
    StateTreeRunStatus Tick(float deltaTime) noexcept;
    StateTreeRunStatus TickUpdateTasks(float deltaTime) noexcept;
    StateTreeRunStatus TickTriggerTransitions() noexcept;

    // 문맥 RequestTransition이다(5.4절 — 바로 처리 마커면 판정에, 아니면 대기열에).
    void RequestTransitionFromContext(const StateTreeTransitionRequest& request) noexcept;

    // 문맥 FinishTask다(5.5절).
    void FinishTask(const StateTreeRuntimeTask& task, StateTreeFinishTaskType type) noexcept;

    // ---- StateTreeExecutionDelegates.cpp (9.12절 — 문맥이 노드 콜백 안에서 부른다)
    Result<void> BindDelegate(const StateTreeDelegateListener& listener,
                              StateTreeDelegateCallback callback) noexcept;
    void BroadcastDelegate(StateTreeIndex16 dispatcher) noexcept;

    // node instance 자리와 그 형식이다(instance 없음은 nullptr·빈 TypeId). node가 지금 콜백 중인
    // 노드가 아니면 Fatal이다.
    void* NodeInstance(const StateTreeRuntimeNode& node, TypeId& type) noexcept;

    // 지금 노드의 묶음(입력 또는 출력)을 복사한다. 모두 복사했으면 참이다(9.13절).
    bool CopyCurrentBindings(StateTreeIndex16 batch) noexcept;

    // 지금 tree의 id다(실행 중이 아니면 0).
    uint32 CurrentTreeId() const noexcept {
        return tree_ != nullptr ? tree_->id : 0;
    }

    // 지금 tree의 template이다.
    const StateTreeTemplate& CurrentTemplate() const noexcept {
        return *templ_;
    }

    // id의 실행 tree를 지금 tree로 둔다(없으면 Fatal). 상태·노드·자리 번호는 모두 지금 tree에서
    // 읽는다(10.10절 SRD86).
    void UseTree(uint32 id) noexcept;

    // 열린 tree들이 쓰는 태그 사전과 객체 접근이 문맥에 있는지다(11.10절). 없으면 Error 뒤
    // 거짓이다. 노드 콜백을 부르는 문맥 호출은 저마다 먼저 확인한다 — 문맥은 호출마다 다를 수 있다.
    // 열린 tree가 없으면(시작 전·멈춘 뒤) 참이다.
    bool CheckOpenTrees() const noexcept;

    // linked로 도는 tree가 root의 문맥 data를 그대로 읽을 수 있는지다. 번호로 읽으므로 순서까지
    // 같아야 한다(10.10·11.17절).
    static bool SharesContextData(const StateTreeTemplate& root,
                                  const StateTreeTemplate& linked) noexcept;

    // 지금 tree의 노드가 쓰는 실행 runtime data다(없으면 nullptr).
    StateTreeInstanceValue* ExecutionRuntime(StateTreeIndex16 index) noexcept;

    // ---- StateTreeExecutionDebug.cpp (14장)
    // event를 보냈다고 알린다(대기열에 넣은 뒤).
    void ReportEvent(StateTreeDebugEventKind kind, const StateTreeEvent& event) noexcept;
    // event를 대기열에서 빼고 알린다. 이미 없으면 거짓이다.
    bool ConsumeEvent(const StateTreeSharedEvent& event) noexcept;

    // 지금 콜백 중인 상태의 실행 id다. 고르는 중이면 선택의 것이 먼저다. 어디에도 없으면 0이다.
    uint32 CurrentStateId() const noexcept;

    // ---- StateTreeExecutionReferences.cpp (8.7절 — StateTreePropertyRef와 StateTreeParameterRef가
    // 부른다)
    // 참조 index가 가리키는 값을 value(end가 말하는 C++ 형식 값이나 묶음 멤버)에 복사하거나
    // value에서 쓴다. 오류는 StateTreePropertyRef의 것이다.
    Result<void> ReadReference(StateTreeIndex16 index, const StateTreePropertyRefType& type,
                               const StateTreeCopyEnd& end, void* value) noexcept;
    Result<void> WriteReference(StateTreeIndex16 index, const StateTreePropertyRefType& type,
                                const StateTreeCopyEnd& end, const void* value) noexcept;
    // 참조가 가리키는 자리가 지금 있는지다.
    bool HasReferenceValue(StateTreeIndex16 index, const StateTreePropertyRefType& type) noexcept;
    // 참조 값의 주소다(C++ 형식 값의 주소가 없거나 자리가 없으면 nullptr).
    void* ReferenceAddress(StateTreeIndex16 index, const StateTreePropertyRefType& type) noexcept;

private:
    friend class StateTreeDebugPhaseScope;

    using EventCandidates = StateTreeEventCandidates;

    // 선택 인자다(4.8절 1).
    struct SelectArgs {
        // 활성으로 보는 경로다(활성 경로 또는 TryFollowTransitions의 지금 선택). SelectState가 쓰는
        // out이 아니어야 한다.
        const StateTreeActiveStates& active;
        // active 앞 몇 개가 소스 경로인지다(0은 소스 없음).
        uint32 sourceCount = 0;
        // target이 든 실행 tree의 id다(부른 에셋의 같은 번호 상태와 섞이지 않게 한다).
        uint32 targetTree = 0;
        StateTreeStateHandle target = StateTreeStateHandle::Invalid();
        StateTreeSelectionFallback fallback = StateTreeSelectionFallback::None;
        // 지금 걷는 tree의 규칙에 전환의 변화 규칙을 얹은 것이다(10.12절).
        StateTreeStateSelectionRules rules = StateTreeStateSelectionRules::Default;
        // 요청한 OnEvent 전환의 event다(없으면 빈 포인터 — 대상 상태가 먼저 쓴다, 9.7절 1).
        StateTreeSharedEvent event{};
        // active와 같은 번호의 event다(TryFollowTransitions의 지금 선택만 — 그대로 남는 상태가
        // 이어 가진다).
        Span<const StateTreeSharedEvent> activeEvents{};
    };

    // 걷기의 남은 인자다(UE FSelectStateInternalArguments — 4.8절 3의 P·A·S).
    struct WalkArgs {
        Span<const StateTreeStateHandle> path;
        Span<const StateTreeActiveState> active;
        Span<const StateTreeActiveState> source;
    };

    // 전환 판정 처리기다(4.11절 2 — task가 무효면 상태 처리기). 경로가 가득할 때의 수만큼 stack에
    // 두므로 작게 둔다.
    struct TransitionHandler {
        // task의 노드 번호다.
        StateTreeIndex16 task;
        // 활성 경로 번호다(전역 task는 그 tree의 첫 상태 번호).
        uint8 activeIndex = 0;
        StateTreeTransitionPriority priority = StateTreeTransitionPriority::Normal;
    };

    // 상태 변화 condition event 종류다(4.12절 3).
    enum class ConditionEvent : uint8 {
        EnterState,
        ExitState,
        StateCompleted
    };

    // CallNode가 콜백 뒤 지금 노드·지금 상태 마커를 되돌리는 범위다.
    struct CurrentNodeRestore {
        StateTreeExecutionContext& context;
        const StateTreeRuntimeNode* previousNode;
        StateTreeStateHandle previousState;
        bool previousAfterEvaluation;

        ~CurrentNodeRestore() noexcept {
            context.currentNode_ = previousNode;
            context.currentState_ = previousState;
            context.afterEvaluation_ = previousAfterEvaluation;
        }
    };

    // 판정 함수 동안 바로 처리 마커를 둔다(UE FAllowDirectTransitionsScope — 5.4절 2).
    struct AllowDirectTransitionsScope {
        bool& flag;
        bool previous;

        ~AllowDirectTransitionsScope() noexcept {
            flag = previous;
        }
    };

    // SelectState 동안 선택을 정하고 나갈 때 앞 값으로 되돌린다(follow 전환이 안에서 다시
    // 부른다 — 8.6절).
    struct SelectionScope {
        const StateTreeSelectionResult*& selection;
        const StateTreeSelectionResult* previous;

        ~SelectionScope() noexcept {
            selection = previous;
        }
    };

    // 지금 tree를 정하고 나갈 때 앞의 것으로 되돌린다. 경로를 도는 loop가 상태마다 그 상태의 tree로
    // 바꾼다.
    class TreeScope {
    public:
        TreeScope(StateTreeExecutionCore& core, uint32 tree) noexcept
            : core_(core), previousTemplate_(core.templ_), previousTree_(core.tree_) {
            core.UseTree(tree);
        }

        ~TreeScope() noexcept {
            core_.templ_ = previousTemplate_;
            core_.tree_ = previousTree_;
        }

        TreeScope(const TreeScope&) = delete;
        TreeScope& operator=(const TreeScope&) = delete;

    private:
        StateTreeExecutionCore& core_;
        const StateTreeTemplate* previousTemplate_;
        StateTreeInstanceTree* previousTree_;
    };

    // 이어 간 끝의 참조다(번호는 tree 안의 번호다).
    struct FollowedReference {
        uint32 tree = 0;
        StateTreeIndex16 index;
    };

    // 펼치는 TryFollowTransitions 상태다(handle은 tree 안의 번호다).
    struct FollowedState {
        uint32 tree = 0;
        StateTreeStateHandle state;
    };

    // 전환 판정 하나다. 끝나는 모든 길에서 event 대기열을 비운다(9.5절). host가 있는 실행은 비우지
    // 않는다.
    class ProcessEventsScope {
    public:
        explicit ProcessEventsScope(StateTreeInstanceData& data) noexcept
            : events_(data.host_ == nullptr ? &data.events_ : nullptr) {
        }

        ~ProcessEventsScope() noexcept {
            if (events_ != nullptr) {
                events_->FinishProcessing();
            }
        }

        ProcessEventsScope(const ProcessEventsScope&) = delete;
        ProcessEventsScope& operator=(const ProcessEventsScope&) = delete;

    private:
        StateTreeEventQueue* events_;
    };

    // host가 있는 실행의 전환 처리 전체(판정·나가기·들어가기·미룬 Stop)다. host의 판정 안에서
    // 돌므로, 그동안 보낸 event가 맨 위 판정의 끝을 넘기게 한다(SRD106).
    class HoldEventsScope {
    public:
        explicit HoldEventsScope(StateTreeInstanceData& data) noexcept
            : events_(data.host_ != nullptr ? &data.Root().events_ : nullptr) {
            if (events_ != nullptr) {
                events_->BeginHold();
            }
        }

        ~HoldEventsScope() noexcept {
            if (events_ != nullptr) {
                events_->EndHold();
            }
        }

        HoldEventsScope(const HoldEventsScope&) = delete;
        HoldEventsScope& operator=(const HoldEventsScope&) = delete;

    private:
        StateTreeEventQueue* events_;
    };

    // 판정 하나 동안 지금까지의 알림을 판정용으로 두고, 끝나는 모든 길에서 지운다(9.12절).
    class ProcessBroadcastsScope {
    public:
        explicit ProcessBroadcastsScope(StateTreeInstanceData& data) noexcept;
        ~ProcessBroadcastsScope() noexcept;

        ProcessBroadcastsScope(const ProcessBroadcastsScope&) = delete;
        ProcessBroadcastsScope& operator=(const ProcessBroadcastsScope&) = delete;

    private:
        StateTreeInstanceData& data_;
    };

    // 평가 범위 버퍼를 목록 하나가 쓰는 동안 잡는다. 이미 쓰는 중이면 Fatal이다(4.3절 — 평가는
    // 겹치지 않는다는 계약). 구현은 StateTreeExecutionConditions.cpp다.
    class EvaluationScopeLease {
    public:
        explicit EvaluationScopeLease(StateTreeInstanceData& data) noexcept;
        ~EvaluationScopeLease() noexcept;

        EvaluationScopeLease(const EvaluationScopeLease&) = delete;
        EvaluationScopeLease& operator=(const EvaluationScopeLease&) = delete;

    private:
        StateTreeInstanceData& data_;
    };

    // 복사 묶음 하나가 property function을 부르는 동안의 자리다(10.7절).
    struct FunctionFrame {
        const StateTreeCopyBatch* batch = nullptr;
        uint8* memory = nullptr;
        // bit i는 묶음의 i번째 함수가 결과를 냈는지다(입력을 읽지 못하면 부르지 않는다 — SRD77).
        uint64 ready = 0;
    };

    // 묶음의 함수 instance를 만들고 functions_를 그 자리로 바꾼다. 나갈 때 instance를 없애고 앞
    // 자리로 되돌린다. 버퍼가 쓰이는 중이면(함수가 부른 콜백이 다시 복사한다) 따로 할당한다
    // (SRD79). 구현은 StateTreeExecutionFunctions.cpp다.
    class FunctionScope {
    public:
        FunctionScope(StateTreeExecutionCore& core, const StateTreeCopyBatch& batch) noexcept;
        ~FunctionScope() noexcept;

        FunctionScope(const FunctionScope&) = delete;
        FunctionScope& operator=(const FunctionScope&) = delete;

        // 버퍼나 instance를 만들지 못했으면 거짓이다(Error를 남겼다).
        bool IsReady() const noexcept {
            return ready_;
        }

    private:
        StateTreeExecutionCore& core_;
        FunctionFrame previous_;
        // 버퍼를 빌리지 않고 따로 할당한 블록이다.
        void* owned_ = nullptr;
        bool leased_ = false;
        uint32 made_ = 0;
        bool ready_ = false;
    };

    // 선택 하나가 instance data의 후보 배열에 쌓은 몫이다. 나갈 때 쌓기 전 길이로 되돌린다. 안쪽
    // 선택은 이 뒤에 쌓고 스스로 되돌리므로 걷기 뒤에도 이 몫은 그대로다(10.4절). 구현은
    // StateTreeExecutionUtility.cpp다.
    class CandidateScope {
    public:
        explicit CandidateScope(Array<StateTreeSelectionCandidate>& candidates) noexcept;
        ~CandidateScope() noexcept;

        CandidateScope(const CandidateScope&) = delete;
        CandidateScope& operator=(const CandidateScope&) = delete;

        uint32 Count() const noexcept;
        float ScoreAt(uint32 index) const noexcept;
        // 후보를 빼고 그 상태를 준다. 남은 후보의 순서는 그대로다.
        StateTreeStateHandle Take(uint32 index) noexcept;

    private:
        Array<StateTreeSelectionCandidate>& candidates_;
        usize begin_;
    };

    // ---- StateTreeExecutionDebug.cpp (14장 — 관찰자가 없으면 모두 바로 돌아온다)
    bool IsDebugged() const noexcept {
        return StateTreeDebugEnabled && debugObserver_ != nullptr;
    }

    // 이 실행에 새 번호를 주고 알린다. frame을 만든 뒤에 부른다.
    void BeginDebugRun() noexcept;
    // frame이 없어졌으면 빈 활성 경로와 실행의 끝을 알린다. 단계 범위 밖에서 부른다.
    void EndDebugRun(StateTreeRunStatus status) noexcept;
    // 시작한 주인이 아닌 접근으로 부르면 Error를 한 번 남긴다(14.4절).
    void CheckDebugOwner() noexcept;
    void ReportState(StateTreeDebugEventType type, StateTreeStateHandle state) noexcept;
    // hasInstance가 거짓이면 instance를 싣지 않는다(값을 채우지 못한 condition).
    void ReportNode(StateTreeDebugEventKind kind, StateTreeDebugEventType type,
                    StateTreeStateHandle state, uint32 nodeIndex,
                    StateTreeRunStatus status = StateTreeRunStatus::Unset,
                    bool hasInstance = true) noexcept;
    void ReportTransition(StateTreeDebugEventType type, StateTreeStateHandle source,
                          StateTreeIndex16 transition, StateTreeStateHandle target,
                          StateTreeTransitionPriority priority) noexcept;
    // 받아들인 요청에 에셋 전환의 번호를 적고 알린다.
    void ReportRequest(StateTreeStateHandle source, StateTreeIndex16 transition) noexcept;
    // 고른 요청의 적용을 알린다. 소스 상태를 나가기 전에 부른다.
    void ReportApplying() noexcept;
    void ReportUtility(StateTreeStateHandle state, float score) noexcept;
    void ReportActiveStates() noexcept;
    // 밀린 Push를 낸 뒤 event의 공통 칸을 채워 관찰자에 준다.
    void Report(StateTreeDebugEvent& event) noexcept;
    // 밀린 Push를 낸다. 부른 실행의 것이 먼저다.
    void ReportPhases(StateTreeDebugPhaseScope* scope) noexcept;
    void ReportOpenPhases(StateTreeDebugPhaseScope* scope) noexcept;
    // 이 실행을 노드로 돌리는 host의 밀린 Push나, 열린 단계가 없으면 host의 시작을 낸다.
    void ReportHost(StateTreeInstanceData& host) noexcept;
    // 관찰자가 data의 실행을 처음 보면 Instance Push와 지금 활성 경로를 낸다.
    void Announce(StateTreeInstanceData& data) noexcept;
    // data의 실행이 낸 것으로 공통 칸을 채워 관찰자에 준다.
    void SendToObserver(const StateTreeInstanceData& data, StateTreeDebugEvent& event) noexcept;

    // ---- StateTreeExecutionCore.cpp
    // 노드 콜백을 부른다(지금 노드·지금 상태 마커를 두고 되돌린다 — UE FNodeInstanceDataScope·
    // FCurrentlyProcessedStateScope, 5.6절). 전역 노드는 state가 무효다.
    template <class Call>
    auto CallNode(StateTreeStateHandle state, const StateTreeRuntimeNode& node,
                  Call&& call) noexcept {
        CurrentNodeRestore restore{context_, context_.currentNode_, context_.currentState_,
                                   context_.afterEvaluation_};
        context_.currentNode_ = &node;
        context_.currentState_ = state;
        context_.afterEvaluation_ = false;
        return call();
    }

    // 4.7절 1·4: Tick·나눠 부르는 Tick이 함께 쓰는 앞뒤다(function은 수집 실패 Warning의 이름).
    // prelude가 Running이 아니면 그 결과를 바로 돌려준다.
    StateTreeRunStatus TickPrelude(StringView function) noexcept;
    StateTreeRunStatus TickPostlude() noexcept;
    void ReportTickWhileUpdating() const noexcept;
    // 약한 문맥의 Run 안에서 부른 Stop이다: 다음 갱신이 멈추게 적고 깨운다(9.13절).
    StateTreeRunStatus DeferExternalStop(StateTreeRunStatus completion) noexcept;
    // 4.7절 2·3.
    void TickUpdateTasksInternal(float deltaTime) noexcept;
    void TickTriggerTransitionsInternal() noexcept;

    // 8.5절: 이 실행이 쓸 전역 매개변수의 사본이다(인자 배치가 다르면 Error 뒤 기본값). 할당 실패는
    // 그 오류다.
    Result<PropertyBag> StartGlobalParameters(const StateTreeStartParameters& parameters) noexcept;

    // 5.2절: 시작 대상과 frame 뿌리를 정한다. 실패면 로그 뒤 거짓이다.
    bool FindStartState(const StateTreeStartParameters& parameters, StateTreeStateHandle& target,
                        StateTreeStateHandle& root) noexcept;
    bool StartStateTagMatches(const StateTreeStartStateOverride& startState,
                              const StateTreeCompactState& state) const noexcept;

    // 첫 tree를 지금 tree로 둔다. tree가 없으면(시작 전·끝난 뒤) template만 둔다.
    void UseRootTree() noexcept;
    // 지금 tree의 evaluator를 부른다.
    void TickEvaluators(float deltaTime) noexcept;
    // 노드 번호가 지금 tree의 전역 task인지다.
    bool IsGlobalTask(uint32 nodeIndex) const noexcept;
    uint32 NextStateId() noexcept;
    void RequestStop(StateTreeRunStatus status) noexcept;
    // 지금 tree의 전역 task 완료 칸이다.
    StateTreeTasksCompletionStatus GlobalTasksStatus() noexcept;
    // 활성 경로 activeIndex번 상태의 완료 칸이다.
    StateTreeTasksCompletionStatus StateTasksStatus(uint32 activeIndex) noexcept;
    // 지금 활성인 실행 id이고 완료됐는지다(고르는 중인 새 상태는 완료되지 않았다).
    bool IsActiveCompleted(const StateTreeActiveState& state) noexcept;
    // 활성 경로 activeIndex번 상태의 frame이다.
    StateTreeExecutionFrame& FrameOf(uint32 activeIndex) noexcept;
    // 지금 tree의 상태다.
    const StateTreeCompactState& StateOf(StateTreeStateHandle state) const noexcept;
    // path의 index번 상태다(그 상태의 tree에서 읽는다).
    const StateTreeCompactState& StateAt(const StateTreeActiveStates& path,
                                         uint32 index) const noexcept;
    // path의 index번 상태가 든 tree의 template이다.
    const StateTreeTemplate& TemplateAt(const StateTreeActiveStates& path,
                                        uint32 index) const noexcept;
    const StateTreeRuntimeTask& TaskAt(uint32 nodeIndex) const noexcept;
    const StateTreeRuntimeCondition& ConditionAt(uint32 nodeIndex) const noexcept;
    const StateTreeRuntimeConsideration& ConsiderationAt(uint32 nodeIndex) const noexcept;
    const StateTreeRuntimeEvaluator& EvaluatorAt(uint32 nodeIndex) const noexcept;
    // 노드가 들어가기를 받았는지다(entered는 그 frame이나 tree의 activeNodeIndex다 — 4.10절 2).
    static bool HasEntered(StateTreeIndex16 entered, uint32 nodeIndex) noexcept;

    // 로그 도움이다: 상태 이름(완료 handle·무효 포함), 경로 글, 들여쓰기, enum 이름.
    StringView StateNameOf(StateTreeStateHandle state) const noexcept;
    StringView StateNameAt(const StateTreeActiveStates& path, uint32 index) const noexcept;
    void AppendPath(FixedStringBuilder& out, const StateTreeActiveStates& path) const noexcept;
    static StringView Indent(uint32 depth) noexcept;
    static StringView RunStatusName(StateTreeRunStatus status) noexcept;
    static StringView ChangeTypeName(StateTreeStateChangeType type) noexcept;

    // ---- StateTreeExecutionData.cpp (6.6절)
    // 수집기 안에서 같은 instance data로 부른 Start·Stop·Tick이면 Error 뒤 참이다.
    bool RejectWhileCollecting() noexcept;
    // 문맥 data 검사와 외부 data 수집이다. 실패면 Warning 뒤 거짓. frame이 없으면 startFrame이
    // 아닌 한 보지 않고 성공한다.
    bool CollectActiveExternalData(StringView function, bool startFrame) noexcept;
    bool CheckContextData() noexcept;
    // templ의 외부 data를 모은다. 칸이 모자라면 Error 뒤 거짓이다.
    bool CollectExternalData(const SharedPtr<const StateTreeTemplate>& templ) noexcept;

    // 고르는 동안 쌓은 임시 자리와 빠진 event, 실행 tree의 수다. 실패한 걷기가 넣은 것을 되돌린다.
    struct SelectionScratchMark {
        usize parameters;
        usize droppedEvents;
        usize trees;
    };

    // ---- StateTreeExecutionSelect.cpp (4.8절)
    SelectionScratchMark MarkSelectionScratch() const noexcept;
    void RestoreSelectionScratch(const SelectionScratchMark& mark) noexcept;
    bool SelectState(const SelectArgs& args, StateTreeSelectionResult& out) noexcept;
    bool SelectWalk(const SelectArgs& args, const WalkArgs& walk,
                    StateTreeSelectionResult& out) noexcept;
    // 넣은 상태의 enter condition과 그 아래 걷기다(event 후보마다 부른다). inner는 이 상태 다음
    // 경로·활성이고 소스가 없다. 실패하면 부른 쪽이 out을 되돌린다.
    bool SelectEntered(const SelectArgs& args, const WalkArgs& inner, StateTreeStateHandle entered,
                       StateTreeSelectionResult& out) noexcept;
    // 경로 끝의 상태가 자기 선택 방식대로 잎을 고른다(SelectEntered의 뒷부분).
    bool SelectBehavior(const SelectArgs& args, const WalkArgs& inner, StateTreeStateHandle entered,
                        StateTreeSelectionResult& out) noexcept;
    // next(이 상태 다음 경로·활성)에서 자식 하나를 걷는다.
    bool SelectChild(const SelectArgs& args, const WalkArgs& next, StateTreeStateHandle child,
                     StateTreeSelectionResult& out) noexcept;
    bool SelectChildrenInOrder(const SelectArgs& args, const WalkArgs& next,
                               StateTreeStateHandle parent, StateTreeSelectionResult& out) noexcept;
    // 연결 상태 linked가 부르는 Subtree를 새 frame으로 걷는다(10.9절). next는 linked 다음 활성이다.
    bool SelectLinked(const SelectArgs& args, const WalkArgs& next, StateTreeStateHandle linked,
                      StateTreeSelectionResult& out) noexcept;
    // LinkedAsset 상태 linked가 부르는 에셋을 새 frame으로 걷는다(10.10절 — Trees.cpp). linked가
    // 유지되고 그 아래가 활성이면 그 실행 tree를 이어 쓰고, 아니면 새로 연다. 이어 쓸 tree의 전역이
    // 끝났고 그 규칙이 완료된 것을 새로 만들면 같은 에셋을 새로 연다(10.12절).
    bool SelectLinkedAsset(const SelectArgs& args, const WalkArgs& next,
                           StateTreeStateHandle linked, StateTreeSelectionResult& out) noexcept;
    bool SelectFollowTransitions(const SelectArgs& args, StateTreeStateHandle state,
                                 StateTreeSelectionResult& out) noexcept;
    // 전환 하나를 event로 따라간다. 실패하면 out은 그대로다.
    bool FollowTransition(const StateTreeCompactTransition& transition,
                          const StateTreeSharedEvent& event,
                          StateTreeSelectionResult& out) noexcept;

    // ---- StateTreeExecutionTrees.cpp (10.10절)
    // linked가 부르는 에셋의 실행 tree를 열고 전역 노드를 시작한다. tree는 그 id다. 부를 수 없거나
    // 전역이 바로 끝나면 로그 뒤 거짓이고 연 tree는 없다.
    bool OpenLinkedTree(StateTreeStateHandle linked, const StateTreeSelectionResult& out,
                        uint32& tree) noexcept;
    // templ의 실행 tree를 연다(OpenLinkedTree의 뒤쪽 절반 — 매개변수는 맞춰져 있다).
    bool OpenTreeOf(StateTreeStateHandle linked, const StateTreeSelectionResult& out,
                    const SharedPtr<const StateTreeTemplate>& templ, uint32& tree) noexcept;
    // linked가 부를 template이다. 상태 태그에 맞는 바꾸기 항목이 있으면 그 에셋의 것이고 item이 그
    // 항목이다(없으면 nullptr — 10.11절). 거짓은 부를 에셋이나 template이 없다.
    bool FindLinkedAsset(StateTreeStateHandle linked, SharedPtr<const StateTreeTemplate>& templ,
                         StateTreeLinkedOverrideEntry*& item) noexcept;
    // linked의 태그에 맞는 바꾸기 항목이다(없으면 nullptr). 거짓은 태그 사전이 없다(Error 뒤).
    bool FindLinkedOverride(StateTreeStateHandle linked,
                            StateTreeLinkedOverrideEntry*& item) noexcept;
    // 고르는 중인 상태 selected의 매개변수를 item으로 만든 templ의 전역 매개변수로 바꾼다. 거짓은
    // 할당 실패다(Error·requestedStop 뒤).
    bool UseOverrideParameters(const StateTreeActiveState& selected,
                               StateTreeLinkedOverrideEntry& item,
                               const SharedPtr<const StateTreeTemplate>& templ) noexcept;
    // selected의 매개변수가 templ의 전역 매개변수와 배치가 같은지다(SRD89). 아니면 Error를 남긴다.
    bool ParametersMatch(const StateTreeActiveState& selected,
                         const StateTreeTemplate& templ) noexcept;
    // 할당 실패로 selected가 부르는 에셋에 들어가지 못했음을 알리고 실행을 멈추게 한다(SRD26).
    void FailLinkedAsset(StateTreeStateHandle linked, const StateTreeTemplate& templ,
                         ErrorCode code) noexcept;
    // out의 마지막 상태 linked가 templ을 부를 수 있는지다. 아니면 Error를 남긴다.
    bool CanEnterLinkedAsset(StateTreeStateHandle linked, const StateTreeTemplate& templ,
                             const StateTreeSelectionResult& out) const noexcept;
    // 실행 tree의 전역 노드를 transition으로 멈추고 tree를 없앤다. 지금 tree를 닫으면 안 된다.
    void CloseTree(uint32 id, StateTreeTransitionResult transition) noexcept;
    // 들어가지 않은 실행 tree를 닫는다. status는 전역 노드가 받는 끝난 결과다.
    void DiscardTree(uint32 id, StateTreeRunStatus status) noexcept;
    // 활성에도 selection(없으면 nullptr)에도 없는 실행 tree를 닫는다.
    void CloseUnusedTrees(const StateTreeSelectionResult* selection) noexcept;
    // 활성에서 첫 frame이 다 빠졌거나 유지한 채 나간 tree의 전역 노드를 멈춘다. root는 그 frame의
    // 뿌리다. selection에 없으면 tree도 없앤다.
    void LeaveTree(uint32 id, StateTreeStateHandle root, const StateTreeSelectionResult* selection,
                   StateTreeTransitionResult transition) noexcept;
    // 유지한 채 나간 지금 tree의 전역 노드를 다시 시작한다. 실패하면 부른 연결 상태도 실패로
    // 끝낸다.
    StateTreeRunStatus RestartGlobals(StateTreeTransitionResult transition) noexcept;
    // 전역 task가 끝난 부른 tree가 있는지다.
    bool HasCompletedCalledTree() noexcept;
    // 전역 task가 끝난 활성 tree마다 부른 연결 상태를 그 결과로 끝낸다.
    void CompleteCallers() noexcept;
    // 지금 tree의 전역 매개변수다(부른 연결 상태의 묶음 — 자리가 없으면 nullptr).
    PropertyBag* TreeParameters() noexcept;

    // ---- StateTreeExecutionUtility.cpp (10.3·10.4절 — 자식이 없으면 부모를 고른다)
    bool SelectChildrenAtRandom(const SelectArgs& args, const WalkArgs& next,
                                StateTreeStateHandle parent,
                                StateTreeSelectionResult& out) noexcept;
    bool SelectChildrenWithHighestUtility(const SelectArgs& args, const WalkArgs& next,
                                          StateTreeStateHandle parent,
                                          StateTreeSelectionResult& out) noexcept;
    bool SelectChildrenWeightedByUtility(const SelectArgs& args, const WalkArgs& next,
                                         StateTreeStateHandle parent,
                                         StateTreeSelectionResult& out) noexcept;
    // 상태의 점수다(weight × considerations 식, 없으면 0). 거짓은 평가 범위 instance 만들기
    // 실패다(Error·requestedStop 뒤).
    bool EvaluateUtility(StateTreeStateHandle handle, float& score) noexcept;
    // 거짓은 할당 실패다(Error·requestedStop 뒤).
    bool AddCandidate(StateTreeStateHandle child, float score) noexcept;
    // parent의 모든 자식을 점수와 함께 더한다(positiveOnly면 0점은 뺀다). 거짓은 위와 같다.
    bool AddScoredCandidates(StateTreeStateHandle parent, bool positiveOnly) noexcept;

    // ---- StateTreeExecutionEnterExit.cpp (4.9·4.10절 1·2)
    StateTreeRunStatus EnterState(const StateTreeSelectionResult& selection,
                                  StateTreeTransitionResult transition) noexcept;
    void ExitState(const StateTreeSelectionResult* selection,
                   StateTreeTransitionResult transition) noexcept;
    // 마지막으로 남은 활성 상태에서 나간다(activeIndex번). sustained가 아니면 활성에서 뺀다.
    // transition의 상태와 변화 종류를 채운다.
    void ExitActiveState(uint32 activeIndex, bool sustained,
                         StateTreeTransitionResult& transition) noexcept;
    void StateCompleted() noexcept;
    StateTreeRunStatus StartGlobals(StateTreeTransitionResult transition) noexcept;
    void StopGlobals(StateTreeTransitionResult transition) noexcept;
    // 이어 쓰는 tree의 전역을 Sustained로 멈춘다. 완료된 것을 새로 만들지 않는 규칙이면 완료도
    // 지운다(SRD100).
    void SustainGlobals(StateTreeTransitionResult transition) noexcept;
    // 마지막 활성 상태 뒤에 지금 tree의 frame을 연다(selection이 고른 다음 frame).
    void OpenFrame(StateTreeStateHandle rootState) noexcept;
    // 마지막 활성 상태와 그 event 칸을 뺀다. frame의 첫 상태였으면 그 frame도 없앤다(첫 frame의
    // 실행 칸은 실행이 끝날 때까지 둔다).
    void PopActiveState() noexcept;
    // 매개변수 자리는 선택이 만든 임시 값이 있으면 옮겨 오고 없으면 기본값이다(8.6절).
    Result<void> PushStateSlots(const StateTreeActiveState& entering) noexcept;
    // 마지막 활성 상태의 자리를 없앤다.
    void PopStateSlots() noexcept;

    // ---- StateTreeExecutionTickTasks.cpp (4.10절 3)
    StateTreeRunStatus TickTasks(float deltaTime) noexcept;
    // 지금 tree의 evaluator와 전역 task를 돌고 전역 task 묶음의 결과를 준다.
    StateTreeTaskStatus TickGlobals(float deltaTime) noexcept;
    // owner는 task가 속한 상태다(전역 task는 무효 — 지금 상태 마커). entered는 그 상태의 frame이나
    // 지금 tree의 activeNodeIndex다.
    bool TickTaskRange(StateTreeIndex16 entered, StateTreeStateHandle owner, uint32 begin,
                       uint32 count, StateTreeTasksCompletionStatus& status, bool shouldTick,
                       float deltaTime, uint32 depth) noexcept;

    // ---- StateTreeExecutionTransitions.cpp (4.11절)
    bool TriggerTransitions() noexcept;
    // 활성 경로 앞 pathEnd개와 전역 task만으로 판정을 한 번 한다. 결과는 request_다.
    void EvaluateTransitions(uint32 pathEnd) noexcept;
    // request_가 연결 상태 아래의 frame을 끝내는 요청이면 그 결과로 연결 상태를 끝내고 pathEnd를 그
    // 상태 바로 뒤로 줄인다(10.9절). 거짓이면 그런 요청이 아니다.
    bool CompleteLinkedState(uint32& pathEnd) noexcept;
    // 5.4절 4: 대기열 요청을 넣은 순서대로 판정에 넣고 대기열을 비운다.
    void ConsumePendingRequests() noexcept;
    // FinishTask의 끝이다: 상태(또는 전역)가 끝났으면 적고, task의 끝남을 알린다.
    void MarkTaskFinished(const StateTreeRuntimeTask& task, bool completed,
                          StateTreeTaskStatus previous, StateTreeTaskStatus status) noexcept;
    // 5.4절 3: 판정 밖 요청을 대기열에 넣는다.
    void QueueRequest(const StateTreeTransitionRequest& request) noexcept;
    void TriggerStateTransitions(uint32 activeIndex) noexcept;
    void TriggerCompletionTransitions() noexcept;
    bool RequestTransition(uint32 sourceStateId, StateTreeStateHandle target,
                           StateTreeTransitionPriority priority,
                           StateTreeSelectionFallback fallback,
                           StateTreeTransitionChangeTypeRules rule,
                           const StateTreeSharedEvent& event = {}) noexcept;

    // 이 판정의 요청을 바꾼다. selection은 대상이 상태일 때의 선택이고 옮겨 간다.
    void SetRequest(const StateTreeTransitionResult& transition,
                    StateTreeSelectionResult* selection) noexcept;

    // ---- StateTreeExecutionEvents.cpp (9장)
    // templ이 태그 사전을 쓰는데 문맥에 없으면 Error 뒤 거짓이다(SRD6).
    bool CheckTagDictionary(const StateTreeTemplate& templ) const noexcept;
    // templ이 쓰는 태그 사전과 객체 접근이 문맥에 있는지다(11.10·11.11절). 없으면 Error 뒤
    // 거짓이다.
    bool CheckRequirements(const StateTreeTemplate& templ) const noexcept;
    bool EventMatches(const StateTreeEvent& event,
                      const StateTreeCompactEventDesc& desc) const noexcept;
    // 대기열에서 desc에 맞는 event들의 후보다(지금 있는 것까지).
    EventCandidates QueuedEvents(const StateTreeCompactEventDesc& desc) const noexcept;
    // 상태가 들어갈 때 쓸 event 후보다(9.7절 1–3).
    EventCandidates StateEvents(const SelectArgs& args, StateTreeStateHandle state,
                                bool isTarget) const noexcept;
    // 다음 후보다. 후보가 끝나면 거짓이다(참이어도 event가 비어 있을 수 있다 — event 없이 시도).
    bool NextEvent(EventCandidates& candidates, StateTreeSharedEvent& event) const noexcept;
    // event를 지금 전환 event로 두고 전환 condition을 평가한다.
    bool TestTransitionConditions(StateTreeStateHandle owner,
                                  const StateTreeCompactTransition& transition,
                                  const StateTreeSharedEvent& event) noexcept;
    // 따라간 뒤의 선택 followed에 없는 selection 상태들의 event 가운데 소비할 것을
    // droppedEvents_에 적는다(9.7절). 거짓은 할당 실패다(Error·requestedStop 뒤).
    bool KeepDroppedEvents(const StateTreeSelectionResult& selection,
                           const StateTreeSelectionResult& followed) noexcept;
    // 고른 상태들과 따라가며 빠진 상태들이 받은 event를 그 상태의 consumeEventOnSelect에 따라
    // 대기열에서 뺀다.
    void ConsumeSelectedEvents(const StateTreeSelectionResult& selection) noexcept;
    // binding 소스 state의 event다(고르는 중이면 선택의 것 — 9.7절). 없으면 nullptr이다.
    const StateTreeEvent* FindStateEvent(StateTreeStateHandle state) const noexcept;

    // ---- StateTreeExecutionDelays.cpp (9.11절)
    // 모든 지연 전환의 남은 시간을 줄인다.
    void AdvanceDelayedTransitions(float deltaTime) noexcept;
    // 시간이 다 된 칸에 마커를 단다(판정 처음).
    void MarkExpiredTransitions() noexcept;
    // 마커가 있는 칸을 지운다(판정 끝 — 쓰였는지는 보지 않는다).
    void RemoveExpiredTransitions() noexcept;
    // 활성에서 빠지는 상태의 칸을 지운다.
    void RemoveDelayedTransitionsOf(uint32 stateId) noexcept;
    bool HasExpiredTransition(uint32 stateId) const noexcept;
    // 시간이 다 된 전환을 붙잡은 event로 요청한다. condition은 다시 보지 않는다. 참이면 요청이
    // 성공했다.
    bool RequestExpiredTransition(const StateTreeActiveState& source,
                                  StateTreeIndex16 transitionIndex) noexcept;
    // condition을 지난 지연 전환을 기다리게 한다. 거짓이면 뽑은 시간이 0이라 바로 요청한다. 이미
    // 기다리는 중이거나 칸을 만들지 못해도(Error) 참이다.
    bool DelayTransition(const StateTreeActiveState& source, StateTreeIndex16 transitionIndex,
                         const StateTreeSharedEvent& event) noexcept;

    // ---- StateTreeExecutionDelegates.cpp (9.12절)
    void CallListeners(StateTreeIndex16 dispatcher) noexcept;
    // 활성 상태의 켜진 전환이 dispatcher를 들으면 다음 판정이 볼 목록에 넣는다.
    void MarkBroadcast(StateTreeIndex16 dispatcher) noexcept;
    // 다음 판정이 볼 알림이 있는지다.
    bool HasBroadcasts() const noexcept;
    // 지금 판정이 dispatcher의 알림을 보는지다.
    bool IsProcessingBroadcast(StateTreeIndex16 dispatcher) const noexcept;
    // task의 완료 칸이 previous에서 status로 바뀌었으면 그 끝남을 알린다.
    void BroadcastCompletion(const StateTreeRuntimeTask& task, StateTreeTaskStatus previous,
                             StateTreeTaskStatus status) noexcept;

    // ---- StateTreeExecutionConditions.cpp (4.12절)
    // owner는 목록을 가진 상태다(지금 상태 마커 — 5.6절).
    bool TestConditions(StateTreeStateHandle owner, uint32 begin, uint32 count,
                        StateTreeDebugPhase phase) noexcept;
    // scope 버퍼에 노드 [begin, begin + count)의 instance를 기본값으로 만든다. made는 만든 수다.
    bool MakeScopeInstances(void* scope, uint32 begin, uint32 count, uint32& made) noexcept;
    void DestroyScopeInstances(void* scope, uint32 begin, uint32 made) noexcept;
    // 평가 노드의 instance가 있는 버퍼다(함수는 지금 묶음의 것).
    uint8* ScopeOf(const StateTreeRuntimeNode& node) const noexcept;
    // 평가 범위 instance 만들기가 실패하면(Error·requestedStop 뒤) 아무 condition도 부르지 않고
    // 거짓이다(4.12절 3).
    bool CallStateChangeConditions(StateTreeStateHandle state, ConditionEvent event,
                                   const StateTreeTransitionResult& transition,
                                   StateTreeRunStatus completionStatus) noexcept;

    // ---- StateTreeExecutionBindings.cpp (7.8·7.9절)
    // node instance로 입력 묶음을 복사한다(묶음이 없으면 참). 거짓은 소스 자리 무효·주소 못 얻음·
    // 할당 실패다(7.9절 — 할당 실패는 Error 뒤 requestedStop = Failed).
    bool CopyInputs(const StateTreeRuntimeNode& node) noexcept;
    // node instance에서 출력 묶음을 복사한다(결과는 보지 않는다 — UE 그대로).
    void CopyOutputs(const StateTreeRuntimeNode& node) noexcept;
    // 나가기 처음의 전체 복사다(UE CopyAllBindingsOnActiveInstances(ExitState) — 7.8절).
    void CopyAllBindingsOnExit() noexcept;
    // 그 가운데 지금 tree의 전역 노드 몫이다.
    void CopyGlobalBindingsOnExit() noexcept;
    // 묶음의 함수를 부르고 복사한다.
    StateTreeCopyBatchResult CopyBatch(StateTreeIndex16 batch, void* target) noexcept;
    StateTreeCopyBatchResult CopyRange(const StateTreeCopyBatch& range, void* target) noexcept;
    // 번호의 복사 하나다. sourceRoot는 소스 끝이 시작하는 값이고, 없으면 object가 소스 통째다.
    StateTreeCopyBatchResult CopyValue(uint32 index, void* sourceRoot, ObjectHandle object,
                                       void* target) noexcept;

    // ---- StateTreeExecutionObjects.cpp (12.10절)
    // 객체 단계를 지나 소스 필드를 열고 복사한다. 지날 객체가 없으면 Skipped다.
    StateTreeCopyBatchResult CopyFromObject(uint32 index, void* sourceRoot, ObjectHandle object,
                                            void* target) noexcept;
    // hop의 참조가 가리키는 객체를 찾는다. value는 앞 값이다.
    Result<ObjectHandle> FindHopObject(const StateTreeObjectHop& hop, void* value) noexcept;
    // object의 Soft 참조를 to 끝 값에 쓴다.
    Result<void> WriteSoftReference(const StateTreeCopyEnd& to, void* softValue,
                                    ObjectHandle object) noexcept;
    // 고르는 중인 새 frame의 상태인지다(아직 고르지 않은 상태도 본다). 그 상태의 활성 자리는 아직
    // 없다(10.9절). 뿌리가 바뀐 frame도 새 frame이다(10.10절).
    bool IsInNewFrame(StateTreeStateHandle state) const noexcept;
    // binding 소스 handle의 root 값 주소(객체 소스면 object)를 찾는다. type은 컴파일 때의 root
    // 형식이다. 거짓은 소스 자리 무효다(7.9절).
    bool FindSourceRoot(StateTreeDataHandle handle, TypeId type, void*& memory,
                        ObjectHandle& object) noexcept;
    // node의 instance 값 주소다(없으면 Fatal — 묶음이 있는 노드는 데이터가 있다).
    void* BindingTarget(const StateTreeRuntimeNode& node) noexcept;

    // ---- StateTreeExecutionFunctions.cpp (10.7절)
    // functions_ 묶음의 함수를 순서대로 부른다. 거짓은 할당 실패다(requestedStop 뒤).
    bool ExecuteFunctions() noexcept;
    const StateTreeRuntimePropertyFunction& FunctionAt(uint32 nodeIndex) const noexcept;
    // 함수 instance를 소스로 찾는다. 거짓은 그 함수가 결과를 내지 못했다.
    bool FindFunctionResult(StateTreeDataHandle handle, void*& memory) const noexcept;

    // ---- StateTreeExecutionReferences.cpp (8.7절)
    // 매개변수 ref를 가리키는 참조면 그 ref의 참조로 이어 간 마지막 것이다. 전역 매개변수에 든
    // ref의 번호는 이 tree를 부른 tree의 것이다(10.11절). 자리가 없으면 NotFound, 그 ref가 묶이지
    // 않았거나 이어 간 ref가 돌아오면 NotReady다.
    Result<FollowedReference> FollowReference(StateTreeIndex16 index) noexcept;
    // 참조가 가리키는 값(또는 칸·bit를 담은 struct) 주소다. 자리가 없으면 nullptr이다.
    void* ReferenceValue(const StateTreePropertyReference& reference) noexcept;
    // 이어 간 참조 index의 값 주소다. 형식이 다르면 TypeMismatch, 자리가 없으면 NotFound다.
    Result<void*> ResolveReference(StateTreeIndex16 index,
                                   const StateTreePropertyRefType& type) noexcept;
    const StateTreePropertyReference& ReferenceAt(StateTreeIndex16 index) const noexcept;

    // ---- StateTreeExecutionParameters.cpp (8.6절)
    // 선택에 넣은 selected의 매개변수 자리를 준비하고(없으면 기본값으로 임시 자리를 만든다) 입력
    // 묶음을 복사한다. 거짓은 할당 실패다(Error·requestedStop 뒤). 무효 소스로 빠진 복사는 참이다.
    bool PrepareSelectedParameters(const StateTreeActiveState& selected) noexcept;
    // 상태 id의 임시 자리다(없거나 활성 자리로 옮겼으면 nullptr). 연결 에셋을 바꾸면 같은 id의
    // 자리를 하나 더 넣으므로 마지막 것이 지금 값이다.
    StateTreeInstanceValue* FindSelectedParameters(uint32 stateId) noexcept;
    // selected의 묶음이다: 그 id의 임시 자리 → id가 같은 활성 자리 → nullptr. 같은 상태의 다른
    // id(옛 instance)는 보지 않는다.
    PropertyBag* SelectedParameters(const StateTreeActiveState& selected) noexcept;
    // binding 소스 state의 묶음이다: 선택 경로에 있으면 SelectedParameters, 그 밖에는 활성 자리다.
    PropertyBag* FindStateParameters(StateTreeStateHandle state) noexcept;
    PropertyBag* ActiveParameters(StateTreeStateHandle state) noexcept;
    // copyParameterBindingsOnTick 상태의 입력 묶음을 활성 자리에 복사한다(4.10절 3).
    void CopyParametersOnTick(StateTreeStateHandle state) noexcept;
    // 연결 상태면 입력 묶음을 활성 자리에 복사한다(들어가기·나가기 — 10.9절).
    void CopyLinkedParameters(StateTreeStateHandle state) noexcept;
    void CopyActiveParameters(StateTreeStateHandle state) noexcept;
    // path의 index번째 상태가 연결 상태가 부른 Subtree면 그 연결 상태다(매개변수를 그 상태가
    // 가진다). 아니면 nullptr이다.
    const StateTreeActiveState* ParameterCaller(const StateTreeActiveStates& path,
                                                uint32 index) const noexcept;

    StateTreeExecutionContext& context_;
    StateTreeInstanceData& data_;
    // 지금 tree의 template이다(tree가 없으면 첫 tree가 쓸 것).
    const StateTreeTemplate* templ_;
    // 지금 tree다(실행 중이 아니면 nullptr).
    StateTreeInstanceTree* tree_ = nullptr;
    StateTreeExecutionState& state_;
    // 이 호출의 전환 요청이다(Tick 전환 반복 — 4.7절 3).
    StateTreeRequestedTransition request_;
    // 판정 함수 안이다(바로 처리 마커 — 5.4절 2).
    bool allowDirectTransitions_ = false;
    // 지금 펼치는 TryFollowTransitions 상태들이다(바깥부터 — SRD33).
    FollowedState followChain_[StateTreeMaxFollowDepth];
    uint32 followDepth_ = 0;
    // 지금 걷는 선택이다(SelectState 밖이면 nullptr — 상태 매개변수·상태 event 소스가 본다, 8.6절).
    const StateTreeSelectionResult* selection_ = nullptr;
    // 지금 condition을 평가하는 OnEvent 전환의 event다(그 밖에는 빈 포인터 — 9.6절 1).
    StateTreeSharedEvent transitionEvent_;
    // 고르는 동안 만든 상태 매개변수 임시 자리다(만든 순 — 들어가기가 옮겨 간다, 8.6절).
    Array<StateTreeSelectedParameters> selectedParameters_;
    // TryFollowTransitions가 다른 곳으로 가면서 선택에서 빠진 상태의 event 가운데 요청이 성공하면
    // 소비할 것이다(UE는 SelectionEvents에 남긴다 — 9.7절).
    Array<StateTreeSharedEvent> droppedEvents_;
    // 지금 부르는 함수들의 자리다(함수를 부르지 않으면 비어 있다).
    FunctionFrame functions_;
    // 이 호출의 관찰자다(맨 위 host의 것). 호출하는 동안은 바뀌지 않는다.
    StateTreeDebugObserver* debugObserver_ = nullptr;
};

} // namespace rocks
