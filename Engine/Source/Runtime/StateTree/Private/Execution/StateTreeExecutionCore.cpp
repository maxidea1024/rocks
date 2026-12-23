#include "StateTreeExecutionCore.h"
#include "StateTreeCompletionViews.h"
#include "../StateTreeLog.h"

#include <Core/Move.h>
#include <Platform/Fatal.h>
#include <StateTree/Execution/StateTreeExecutionTypes.h>
#include <StateTree/Runtime/StateTreeRuntimeCondition.h>
#include <StateTree/Runtime/StateTreeRuntimeConsideration.h>
#include <StateTree/Runtime/StateTreeRuntimeEvaluator.h>
#include <StateTree/Runtime/StateTreeRuntimeTask.h>

// 실행기 Start·Stop·Tick과 공용 도움이다(Docs/Design/StateTree 4.5–4.7절).
namespace rocks {

namespace {

// 로그 들여쓰기 한 단계의 칸 수다(UE UE::StateTree::DebugIndentSize).
constexpr uint32 StateTreeLogIndentSize = 2;

// 들여쓰기 글자다(깊이 상한 + 1단계까지).
constexpr char StateTreeLogIndentText[] = "                    ";

static_assert(sizeof(StateTreeLogIndentText) - 1 >=
                  (StateTreeMaxActiveStates + 2) * StateTreeLogIndentSize,
              "indent text covers the deepest active state");

} // namespace

StateTreeExecutionCore::StateTreeExecutionCore(StateTreeExecutionContext& context) noexcept
    : context_(context), data_(context.data_), templ_(context.data_.Template()),
      state_(context.data_.state_), selectedParameters_(context.data_.allocator_),
      droppedEvents_(context.data_.allocator_) {
    UseRootTree();
    if (StateTreeDebugEnabled) {
        debugObserver_ = data_.Root().debugObserver_;
    }
}

void StateTreeExecutionCore::UseRootTree() noexcept {
    tree_ = data_.trees_.IsEmpty() ? nullptr : data_.trees_[0].Get();
    templ_ = data_.Template();
}

void StateTreeExecutionCore::UseTree(uint32 id) noexcept {
    if (tree_ != nullptr && tree_->id == id) {
        return;
    }

    StateTreeInstanceTree* const tree = data_.FindTree(id);
    if (tree == nullptr) {
        platform::Fatal("StateTree execution tree is missing");
    }

    tree_ = tree;
    templ_ = tree->templ.Get();
}

StateTreeRunStatus
StateTreeExecutionCore::Start(const StateTreeStartParameters& parameters) noexcept {
    if (RejectWhileCollecting()) {
        return StateTreeRunStatus::Failed;
    }

    // 4.5절 2: 노드 콜백 안에서 부른 Start(UE ensure).
    if (state_.phase != StateTreeUpdatePhase::Unset) {
        Log::Error(LogStateTree, "State Tree ({Asset}) can't be started while it is updating",
                   templ_->AssetName());
        return StateTreeRunStatus::Failed;
    }

    // 8.5절: 멈추기·되돌리기 앞에 사본을 만든다. 인자가 이 data의 GlobalParameters()여도(지금
    // 값으로 다시 시작) 값을 잃지 않는다.
    auto globalParameters = StartGlobalParameters(parameters);
    if (state_.treeRunStatus == StateTreeRunStatus::Running) {
        // 나가기 콜백도 쓰는 것이 있어야 한다. 없으면 돌던 tree를 그대로 둔다.
        if (!CheckOpenTrees()) {
            return StateTreeRunStatus::Failed;
        }

        Stop(StateTreeRunStatus::Stopped);
    }

    // 4.5절 4a: 실행 상태를 초기값으로 되돌린다(요청 대기열 포함). 시작 대상 찾기가 실패해도
    // 실행 상태는 시작 전이다(UE InstanceData.Reset 1493 뒤 GetSelectStartStateInfo 1520).
    data_.ResetExecution();
    UseRootTree();
    if (!globalParameters) {
        Log::Error(LogStateTree, "State Tree ({Asset}) can't be started: {Code}",
                   templ_->AssetName(), ErrorCodeName(globalParameters.Error()));
        return StateTreeRunStatus::Failed;
    }

    // 노드와 event 서술이 쓰는 것이 없는 문맥으로는 시작하지 않는다(9.3·11.10절).
    if (!CheckRequirements(*templ_)) {
        return StateTreeRunStatus::Failed;
    }

    data_.globalParameters_ = Move(globalParameters.Value());
    state_.random.Seed(parameters.randomSeed.HasValue() ? parameters.randomSeed.Value()
                                                        : StateTreeDefaultRandomSeed);
    StateTreeStateHandle startTarget;
    StateTreeStateHandle frameRoot;
    if (!FindStartState(parameters, startTarget, frameRoot)) {
        return StateTreeRunStatus::Failed;
    }

    // 6.6절: 시작 frame 기준 수집이다(UE :1549 — 실패면 실행 상태는 시작 전).
    if (!CollectActiveExternalData("Start", true)) {
        return StateTreeRunStatus::Failed;
    }

    // 4.5절 4b: frame을 만든다(SRD26 — 그 자리 Failed는 이 단계뿐이다).
    if (auto made = data_.CreateFrame(frameRoot); !made) {
        Log::Error(LogStateTree, "State Tree ({Asset}) can't be started: {Code}",
                   templ_->AssetName(), ErrorCodeName(made.Error()));
        data_.ResetExecution();
        return StateTreeRunStatus::Failed;
    }

    UseRootTree();
    BeginDebugRun();
    StateTreeDebugPhaseScope starting(*this, StateTreeDebugPhase::StartTree);
    state_.phase = StateTreeUpdatePhase::StartTree;

    StateTreeTransitionResult startTransition;
    startTransition.changeType = StateTreeStateChangeType::Changed;
    startTransition.currentRunStatus = StateTreeRunStatus::Running;
    StateTreeRunStatus globalStatus = StartGlobals(startTransition);
    if (globalStatus == StateTreeRunStatus::Running) {
        // UE 1570: 시작 때는 evaluator만 tick한다.
        TickEvaluators(0.0f);
        state_.treeRunStatus = StateTreeRunStatus::Running;
        state_.lastTickStatus = StateTreeRunStatus::Unset;

        SelectArgs args{state_.activeStates};
        args.targetTree = tree_->id;
        args.target = startTarget;
        args.rules = templ_->StateSelectionRules();
        StateTreeSelectionResult selection;
        if (SelectState(args, selection)) {
            // UE 1599: 들어가기 전환의 대상은 frame 뿌리다(시작 태그로 고른 상태가 아니다).
            StateTreeTransitionResult enterTransition;
            enterTransition.targetState = frameRoot;
            enterTransition.currentRunStatus = StateTreeRunStatus::Unset;
            state_.lastTickStatus = EnterState(selection, enterTransition);
            if (state_.lastTickStatus != StateTreeRunStatus::Running) {
                StateCompleted();
            }

            if (state_.activeStates.IsEmpty()) {
                Log::Error(LogStateTree,
                           "State Tree ({Asset}) failed to enter the initial state. Check that the "
                           "State Tree logic can always select a state at start.",
                           templ_->AssetName());
                globalStatus = StateTreeRunStatus::Failed;
                state_.treeRunStatus = StateTreeRunStatus::Failed;
            }
        } else {
            Log::Error(LogStateTree,
                       "State Tree ({Asset}) failed to select the initial state. Check that the "
                       "State Tree logic can always select a state at start.",
                       templ_->AssetName());
            globalStatus = StateTreeRunStatus::Failed;
            state_.treeRunStatus = StateTreeRunStatus::Failed;
        }
    }

    if (globalStatus != StateTreeRunStatus::Running) {
        state_.treeRunStatus = globalStatus;
    }

    // 4.5절 9: 활성 상태가 없으므로 전역만 멈추고 frame을 없앤다.
    if (state_.treeRunStatus != StateTreeRunStatus::Running) {
        StateTreeTransitionResult stopTransition;
        stopTransition.targetState = StateTreeCompletionHandle(globalStatus);
        stopTransition.currentRunStatus = globalStatus;
        stopTransition.changeType = StateTreeStateChangeType::Changed;
        StopGlobals(stopTransition);
        data_.DestroyFrame();
        UseRootTree();
    }

    state_.phase = StateTreeUpdatePhase::Unset;
    StateTreeRunStatus result = state_.treeRunStatus;
    starting.Close();
    EndDebugRun(result);
    if (state_.requestedStop != StateTreeRunStatus::Unset &&
        result == StateTreeRunStatus::Running) {
        result = Stop(state_.requestedStop);
    }

    return result;
}

Result<PropertyBag>
StateTreeExecutionCore::StartGlobalParameters(const StateTreeStartParameters& parameters) noexcept {
    const PropertyBag& defaults = templ_->DefaultParameters();
    const PropertyBag* source = &defaults;
    if (parameters.globalParameters != nullptr) {
        // 같은 id라도 멤버 형식 revision이 바뀐 배치가 있으므로 배치 주소로 비교한다(8.2절).
        if (parameters.globalParameters->Layout() == defaults.Layout()) {
            source = parameters.globalParameters;
        } else {
            Log::Error(LogStateTree,
                       "State Tree ({Asset}) start parameters don't match the layout of the tree's "
                       "parameters. The default values are used",
                       templ_->AssetName());
        }
    }

    return source->TryClone(data_.allocator_);
}

StateTreeRunStatus StateTreeExecutionCore::Stop(StateTreeRunStatus completion) noexcept {
    if (RejectWhileCollecting()) {
        return StateTreeRunStatus::Failed;
    }

    // 빌려준 문맥에는 나가기 콜백이 쓸 문맥 data가 없다 — 수집하지 않고 미룬다(SRD72). 온전한
    // 문맥이어도 약한 문맥의 Run 안이면 콜백이 도는 중이라 똑같이 미룬다.
    if (context_.lent_ || state_.phase == StateTreeUpdatePhase::External) {
        return DeferExternalStop(completion);
    }

    // 6.6절: 미룰 Stop도 먼저 수집한다(UE :1689 순서). 실패면 멈추지 않는다.
    if (!CollectActiveExternalData("Stop", false)) {
        return StateTreeRunStatus::Failed;
    }

    if (completion == StateTreeRunStatus::Unset || completion == StateTreeRunStatus::Running) {
        completion = StateTreeRunStatus::Stopped;
    }

    // 4.6절 3: 갱신 중이면 미룬다(Start·Tick 끝이 처리하고 Stop 안이면 5가 지운다).
    if (state_.phase != StateTreeUpdatePhase::Unset) {
        Log::Trace(LogStateTree, "Deferring Stop at the end of the update");
        state_.requestedStop = completion;
        return StateTreeRunStatus::Running;
    }

    // 나가기 콜백이 쓰는 것이 없는 문맥으로는 멈추지 않는다(11.10절).
    if (!CheckOpenTrees()) {
        return StateTreeRunStatus::Failed;
    }

    CheckDebugOwner();
    StateTreeDebugPhaseScope stopping(*this, StateTreeDebugPhase::StopTree);
    state_.phase = StateTreeUpdatePhase::StopTree;
    StateTreeRunStatus result = state_.treeRunStatus;
    if (state_.treeRunStatus == StateTreeRunStatus::Running) {
        StateTreeTransitionResult transition;
        transition.targetState = StateTreeCompletionHandle(completion);
        transition.currentRunStatus = completion;
        ExitState(nullptr, transition);
        result = completion;
    }

    stopping.Close();
    EndDebugRun(result);
    // 4.6절 5: UE InstanceData.Reset — treeRunStatus도 Unset이 된다.
    data_.ResetExecution();
    UseRootTree();
    return result;
}

StateTreeRunStatus
StateTreeExecutionCore::DeferExternalStop(StateTreeRunStatus completion) noexcept {
    const bool updating = state_.phase != StateTreeUpdatePhase::External;
    if (!updating && state_.treeRunStatus != StateTreeRunStatus::Running) {
        return state_.treeRunStatus;
    }

    const bool finished =
        completion != StateTreeRunStatus::Unset && completion != StateTreeRunStatus::Running;
    Log::Trace(LogStateTree, "Deferring Stop until the next update");
    state_.requestedStop = finished ? completion : StateTreeRunStatus::Stopped;
    data_.WakeFor(StateTreeTickReason::StopRequest);
    return StateTreeRunStatus::Running;
}

StateTreeRunStatus StateTreeExecutionCore::Tick(float deltaTime) noexcept {
    const StateTreeRunStatus prelude = TickPrelude("Tick");
    if (prelude != StateTreeRunStatus::Running) {
        return prelude;
    }

    StateTreeDebugPhaseScope ticking(*this, StateTreeDebugPhase::TickStateTree);
    TickUpdateTasksInternal(deltaTime);
    const HoldEventsScope events(data_);
    TickTriggerTransitionsInternal();
    ticking.Close();
    return TickPostlude();
}

StateTreeRunStatus StateTreeExecutionCore::TickUpdateTasks(float deltaTime) noexcept {
    const StateTreeRunStatus prelude = TickPrelude("TickUpdateTasks");
    if (prelude != StateTreeRunStatus::Running) {
        return prelude;
    }

    StateTreeDebugPhaseScope ticking(*this, StateTreeDebugPhase::TickStateTree);
    TickUpdateTasksInternal(deltaTime);
    ticking.Close();
    return TickPostlude();
}

StateTreeRunStatus StateTreeExecutionCore::TickTriggerTransitions() noexcept {
    const StateTreeRunStatus prelude = TickPrelude("TickTriggerTransitions");
    if (prelude != StateTreeRunStatus::Running) {
        return prelude;
    }

    StateTreeDebugPhaseScope ticking(*this, StateTreeDebugPhase::TickStateTree);
    const HoldEventsScope events(data_);
    TickTriggerTransitionsInternal();
    ticking.Close();
    return TickPostlude();
}

StateTreeRunStatus StateTreeExecutionCore::TickPrelude(StringView function) noexcept {
    // 4.7절 1(UE TickPrelude — 수집이 실행 상태 검사보다 먼저다, 6.6절).
    if (RejectWhileCollecting()) {
        return StateTreeRunStatus::Failed;
    }

    // 빌려준 문맥은 늘 갱신 중이다. 문맥 data가 없으므로 수집보다 먼저 거부한다.
    if (context_.lent_) {
        ReportTickWhileUpdating();
        return StateTreeRunStatus::Failed;
    }

    if (!CollectActiveExternalData(function, false)) {
        return StateTreeRunStatus::Failed;
    }

    if (state_.treeRunStatus != StateTreeRunStatus::Running) {
        return state_.treeRunStatus;
    }

    if (state_.phase != StateTreeUpdatePhase::Unset) {
        ReportTickWhileUpdating();
        return StateTreeRunStatus::Failed;
    }

    // 문맥은 호출마다 다를 수 있으므로 부른 에셋의 것도 다시 본다.
    if (!CheckOpenTrees()) {
        return StateTreeRunStatus::Failed;
    }

    CheckDebugOwner();
    state_.phase = StateTreeUpdatePhase::TickStateTree;
    return StateTreeRunStatus::Running;
}

void StateTreeExecutionCore::ReportTickWhileUpdating() const noexcept {
    Log::Error(LogStateTree, "State Tree ({Asset}) can't be ticked while it is updating",
               templ_->AssetName());
}

StateTreeRunStatus StateTreeExecutionCore::TickPostlude() noexcept {
    // 4.7절 4(UE TickPostlude).
    state_.phase = StateTreeUpdatePhase::Unset;
    if (state_.requestedStop != StateTreeRunStatus::Unset) {
        Log::Trace(LogStateTree, "Processing the deferred Stop");
        return Stop(state_.requestedStop);
    }

    EndDebugRun(state_.treeRunStatus);
    return state_.treeRunStatus;
}

void StateTreeExecutionCore::TickUpdateTasksInternal(float deltaTime) noexcept {
    // 4.7절 2(UE TickUpdateTasksInternal).
    if (state_.requestedStop != StateTreeRunStatus::Unset) {
        return;
    }

    const float clampedDelta = deltaTime > 0.0f ? deltaTime : 0.0f;
    AdvanceDelayedTransitions(clampedDelta);
    const StateTreeRunStatus previous = state_.lastTickStatus;
    state_.lastTickStatus = TickTasks(clampedDelta);
    if (state_.lastTickStatus != StateTreeRunStatus::Running &&
        state_.requestedStop == StateTreeRunStatus::Unset &&
        previous == StateTreeRunStatus::Running) {
        StateCompleted();
    }
}

void StateTreeExecutionCore::TickTriggerTransitionsInternal() noexcept {
    // 4.7절 3(UE TickTriggerTransitionsInternal — 실패한 들어가기가 같은 Tick에 새 상태를 찾게
    // 반복한다).
    if (state_.requestedStop != StateTreeRunStatus::Unset) {
        return;
    }

    const StateTreeDebugPhaseScope phase(*this, StateTreeDebugPhase::TickTransitions);
    for (uint32 iteration = 0; iteration < StateTreeMaxTransitionIterations; ++iteration) {
        if (TriggerTransitions()) {
            const StateTreeDebugPhaseScope applying(*this, StateTreeDebugPhase::ApplyTransitions);
            ReportApplying();
            const bool completion = request_.transition.targetState.IsCompletionState();
            ExitState(completion ? nullptr : &request_.selection, request_.transition);
            if (completion) {
                // 나가기가 전역을 멈추고 frame을 없앴다.
                state_.treeRunStatus = StateTreeCompletionStatusOf(request_.transition.targetState);
                break;
            }

            state_.lastTickStatus = EnterState(request_.selection, request_.transition);
            request_ = StateTreeRequestedTransition{};
            if (state_.lastTickStatus != StateTreeRunStatus::Running) {
                StateCompleted();
            }
        }

        // 들어가기·나가기에서 알린 것도 이 Tick에 판정한다(9.12절 — UE 2028).
        if (state_.lastTickStatus == StateTreeRunStatus::Running && !HasBroadcasts()) {
            break;
        }
    }
}

void* StateTreeExecutionCore::NodeInstance(const StateTreeRuntimeNode& node,
                                           TypeId& type) noexcept {
    if (context_.currentNode_ != &node) {
        platform::Fatal("StateTree node instance read outside of that node's callback");
    }

    type = TypeId{};
    const StateTreeDataHandle handle = node.InstanceDataHandle();
    if (handle.source == StateTreeDataSourceType::EvaluationScopeInstanceData) {
        // 평가 범위 instance는 그 목록을 평가하는 동안만 산다.
        if (context_.afterEvaluation_) {
            return nullptr;
        }

        type = templ_->InstanceTemplates()[node.InstanceTemplateIndex().value].Type().Id();
        return ScopeOf(node) + node.EvaluationScopeOffset();
    }

    const StateTreeInstanceValue* const slot = data_.Slot(handle, *tree_);
    if (slot == nullptr || slot->IsEmpty()) {
        return nullptr;
    }

    type = slot->Type().Id();
    return const_cast<void*>(slot->Data());
}

void StateTreeExecutionCore::TickEvaluators(float deltaTime) noexcept {
    const uint32 end = static_cast<uint32>(templ_->EvaluatorsBegin()) + templ_->EvaluatorsNum();
    for (uint32 index = templ_->EvaluatorsBegin(); index < end; ++index) {
        const StateTreeRuntimeEvaluator& evaluator = EvaluatorAt(index);
        // 유지한 채 멈춘 전역을 다시 시작하기 전에 들어가기가 실패하면 시작하지 않은 채로 남는다.
        if (!HasEntered(tree_->activeNodeIndex, index)) {
            Log::Trace(LogStateTree,
                       "  Skipped 'Tick' for evaluator that didn't get the TreeStart: '{Node}'",
                       evaluator.NodeName());
            return;
        }

        static_cast<void>(CopyInputs(evaluator));
        Log::Trace(LogStateTree, "  Tick: '{Node}'", evaluator.NodeName());
        CallNode(StateTreeStateHandle::Invalid(), evaluator,
                 [&]() noexcept { evaluator.Tick(context_, deltaTime); });
        CopyOutputs(evaluator);
        ReportNode(StateTreeDebugEventKind::Evaluator, StateTreeDebugEventType::Ticked,
                   StateTreeStateHandle::Invalid(), index);
    }
}

bool StateTreeExecutionCore::IsGlobalTask(uint32 nodeIndex) const noexcept {
    const uint32 begin = templ_->GlobalTasksBegin();
    return nodeIndex >= begin && nodeIndex < begin + templ_->GlobalTasksNum();
}

uint32 StateTreeExecutionCore::NextStateId() noexcept {
    ++state_.uniqueIdGenerator;
    if (state_.uniqueIdGenerator == 0) {
        ++state_.uniqueIdGenerator;
    }

    return state_.uniqueIdGenerator;
}

uint32 StateTreeExecutionCore::CurrentStateId() const noexcept {
    const uint32 selected = selection_ != nullptr
                                ? selection_->states.IdOf(context_.currentState_, CurrentTreeId())
                                : 0;
    return selected != 0 ? selected
                         : state_.activeStates.IdOf(context_.currentState_, CurrentTreeId());
}

void StateTreeExecutionCore::RequestStop(StateTreeRunStatus status) noexcept {
    state_.requestedStop = StateTreePriorityRunStatus(state_.requestedStop, status);
    // 갱신 밖(약한 문맥의 Run)에서 생긴 실패다. 자는 tree도 다음 Tick에 멈추게 한다.
    data_.WakeFor(StateTreeTickReason::StopRequest);
}

StateTreeTasksCompletionStatus StateTreeExecutionCore::GlobalTasksStatus() noexcept {
    return StateTreeGlobalTasksView(*tree_);
}

StateTreeTasksCompletionStatus
StateTreeExecutionCore::StateTasksStatus(uint32 activeIndex) noexcept {
    return StateTreeStateTasksView(FrameOf(activeIndex), StateAt(state_.activeStates, activeIndex));
}

bool StateTreeExecutionCore::IsActiveCompleted(const StateTreeActiveState& state) noexcept {
    const uint32 activeIndex = state_.activeStates.IndexOfReverse(state.id);
    return activeIndex < state_.activeStates.Num() && StateTasksStatus(activeIndex).IsCompleted();
}

StateTreeExecutionFrame& StateTreeExecutionCore::FrameOf(uint32 activeIndex) noexcept {
    return data_.frames_[state_.activeStates.FrameOf(activeIndex)];
}

const StateTreeCompactState&
StateTreeExecutionCore::StateOf(StateTreeStateHandle state) const noexcept {
    const Span<const StateTreeCompactState> states = templ_->States();
    if (state.index >= states.Size()) {
        platform::Fatal("StateTree state handle is out of range");
    }

    return states[state.index];
}

const StateTreeCompactState& StateTreeExecutionCore::StateAt(const StateTreeActiveStates& path,
                                                             uint32 index) const noexcept {
    return TemplateAt(path, index).States()[path[index].state.index];
}

const StateTreeTemplate& StateTreeExecutionCore::TemplateAt(const StateTreeActiveStates& path,
                                                            uint32 index) const noexcept {
    const uint32 id = path.TreeOf(index);
    if (id == CurrentTreeId()) {
        return *templ_;
    }

    const StateTreeInstanceTree* const tree = data_.FindTree(id);
    if (tree == nullptr) {
        platform::Fatal("StateTree execution tree is missing");
    }

    return *tree->templ;
}

StateTreeInstanceValue* StateTreeExecutionCore::ExecutionRuntime(StateTreeIndex16 index) noexcept {
    return index.IsValid() ? &tree_->runtime->values[index.value] : nullptr;
}

const StateTreeRuntimeTask& StateTreeExecutionCore::TaskAt(uint32 nodeIndex) const noexcept {
    const StateTreeRuntimeNode& node = templ_->Node(nodeIndex);
    if (node.Kind() != StateTreeNodeKind::Task) {
        platform::Fatal("StateTree node is not a task");
    }

    return static_cast<const StateTreeRuntimeTask&>(node);
}

const StateTreeRuntimeCondition&
StateTreeExecutionCore::ConditionAt(uint32 nodeIndex) const noexcept {
    const StateTreeRuntimeNode& node = templ_->Node(nodeIndex);
    if (node.Kind() != StateTreeNodeKind::Condition) {
        platform::Fatal("StateTree node is not a condition");
    }

    return static_cast<const StateTreeRuntimeCondition&>(node);
}

const StateTreeRuntimeConsideration&
StateTreeExecutionCore::ConsiderationAt(uint32 nodeIndex) const noexcept {
    const StateTreeRuntimeNode& node = templ_->Node(nodeIndex);
    if (node.Kind() != StateTreeNodeKind::Consideration) {
        platform::Fatal("StateTree node is not a consideration");
    }

    return static_cast<const StateTreeRuntimeConsideration&>(node);
}

const StateTreeRuntimeEvaluator&
StateTreeExecutionCore::EvaluatorAt(uint32 nodeIndex) const noexcept {
    const StateTreeRuntimeNode& node = templ_->Node(nodeIndex);
    if (node.Kind() != StateTreeNodeKind::Evaluator) {
        platform::Fatal("StateTree node is not an evaluator");
    }

    return static_cast<const StateTreeRuntimeEvaluator&>(node);
}

bool StateTreeExecutionCore::HasEntered(StateTreeIndex16 entered, uint32 nodeIndex) noexcept {
    return entered.IsValid() && nodeIndex <= entered.value;
}

StringView StateTreeExecutionCore::StateNameOf(StateTreeStateHandle state) const noexcept {
    if (state == StateTreeStateHandle::Succeeded()) {
        return "Succeeded";
    }

    if (state == StateTreeStateHandle::Failed()) {
        return "Failed";
    }

    if (state == StateTreeStateHandle::Stopped()) {
        return "Stopped";
    }

    if (!state.IsValid() || state.index >= templ_->States().Size()) {
        return "(none)";
    }

    return templ_->StateName(state);
}

StringView StateTreeExecutionCore::StateNameAt(const StateTreeActiveStates& path,
                                               uint32 index) const noexcept {
    return TemplateAt(path, index).StateName(path[index].state);
}

void StateTreeExecutionCore::AppendPath(FixedStringBuilder& out,
                                        const StateTreeActiveStates& path) const noexcept {
    for (uint32 index = 0; index < path.Num(); ++index) {
        if (index != 0) {
            out.Append(".");
        }

        out.Append(StateNameAt(path, index));
    }
}

StringView StateTreeExecutionCore::Indent(uint32 depth) noexcept {
    const uint32 limit = StateTreeMaxActiveStates + 2;
    return StringView(StateTreeLogIndentText,
                      (depth < limit ? depth : limit) * StateTreeLogIndentSize);
}

StringView StateTreeExecutionCore::RunStatusName(StateTreeRunStatus status) noexcept {
    switch (status) {
    case StateTreeRunStatus::Running:
        return "Running";
    case StateTreeRunStatus::Stopped:
        return "Stopped";
    case StateTreeRunStatus::Succeeded:
        return "Succeeded";
    case StateTreeRunStatus::Failed:
        return "Failed";
    default:
        return "Unset";
    }
}

StringView StateTreeExecutionCore::ChangeTypeName(StateTreeStateChangeType type) noexcept {
    switch (type) {
    case StateTreeStateChangeType::Changed:
        return "Changed";
    case StateTreeStateChangeType::Sustained:
        return "Sustained";
    default:
        return "None";
    }
}

} // namespace rocks
