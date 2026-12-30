#include <Platform/Fatal.h>
#include <StateTree/Execution/StateTreeExecutionContext.h>
#include <StateTree/StateTreeBuildContext.h>
#include <StateTree/StateTreeLinker.h>
#include <StateTreeTestFixtures/ProbeCondition.h>
#include <StateTreeTestFixtures/ProbeConditionRuntime.h>
#include <StateTreeTestFixtures/ProbeConsideration.h>
#include <StateTreeTestFixtures/ProbeConsiderationRuntime.h>
#include <StateTreeTestFixtures/ProbeEvaluator.h>
#include <StateTreeTestFixtures/ProbeEvaluatorRuntime.h>
#include <StateTreeTestFixtures/ProbeExecutionRuntimeData.generated.h>
#include <StateTreeTestFixtures/ProbeExecutionRuntimeData.h>
#include <StateTreeTestFixtures/ProbeFunction.h>
#include <StateTreeTestFixtures/ProbeFunctionInstanceData.generated.h>
#include <StateTreeTestFixtures/ProbeFunctionRuntime.h>
#include <StateTreeTestFixtures/ProbeTask.h>
#include <StateTreeTestFixtures/ProbeTaskRuntime.h>
#include <StateTreeTestFixtures/PropertyRefCallback.h>
#include <StateTreeTestFixtures/ProbeAllocatingInstanceData.generated.h>
#include <StateTreeTestFixtures/TestTaskInstanceData.generated.h>

// 실행 시험 노드(ProbeTask·ProbeCondition·ProbeConsideration·ProbeEvaluator·ProbeFunction)의 실행
// 노드다(Docs/Design/StateTree 4.14절). 콜백을 TestCallLog에 기록한다.
namespace rocks::state_tree_fixture {

namespace {

void ProbeRecord(TestCallLog* log, const StateTreeRuntimeNode& node, TestCall call,
                 StateTreeStateChangeType changeType, StateTreeStateHandle state,
                 StateTreeRunStatus status, int32 value,
                 StateTreeStateHandle target = StateTreeStateHandle{}) noexcept {
    if (log != nullptr) {
        log->Add(node.NodeName(), call, changeType, state, status, value, target);
    }
}

// 실행 중 전역 매개변수를 바꾼다(실패는 시험 구성 오류다).
void ProbeSetGlobals(StateTreeExecutionContext& context, const PropertyBag* parameters) noexcept {
    if (parameters != nullptr && !context.SetGlobalParameters(*parameters)) {
        platform::Fatal("Probe node could not set the global parameters");
    }
}

void ProbeCountRuntime(StateTreeExecutionContext& context,
                       const StateTreeRuntimeNode& node) noexcept {
    if (node.ExecutionRuntimeIndex().IsValid()) {
        ++context.ExecutionRuntimeDataAs<ProbeExecutionRuntimeData>(node)->count;
    }
}

void ProbeCountLive(int32* live, int32 delta) noexcept {
    if (live != nullptr) {
        *live += delta;
    }
}

} // namespace

Result<UniquePtr<StateTreeRuntimeNode>>
ProbeTask::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    return context.MakeNode<ProbeTaskRuntime>(*this);
}

StateTreeInstanceDefaults ProbeTask::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

Result<void> ProbeTask::CompileInstance(StateTreeBuildContext& context,
                                        void* compiled) const noexcept {
    static_cast<TestTaskInstanceData*>(compiled)->value += compileAdds;
    if (compileLinkFails) {
        static_cast<void>(context.Linker().LinkExternalData(
            TypeId{}, StateTreeExternalDataRequirement::Required));
    }

    if (compileNeedsAccess) {
        context.RequireTagDictionary();
        context.RequireObjectAccess();
    }

    return compileError == ErrorCode::None ? Result<void>::Success()
                                           : Result<void>::Failure(compileError);
}

Result<UniquePtr<StateTreeRuntimeNode>>
ProbeCondition::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    return context.MakeNode<ProbeConditionRuntime>(*this);
}

StateTreeInstanceDefaults ProbeCondition::InstanceDefaults() const noexcept {
    return allocatingInstance ? StateTreeInstanceDefaults::Of(allocating)
                              : StateTreeInstanceDefaults::Of(instance);
}

Result<UniquePtr<StateTreeRuntimeNode>>
ProbeConsideration::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    return context.MakeNode<ProbeConsiderationRuntime>(*this);
}

StateTreeInstanceDefaults ProbeConsideration::InstanceDefaults() const noexcept {
    if (!defaults.IsEmpty()) {
        return defaults;
    }

    return allocatingInstance ? StateTreeInstanceDefaults::Of(allocating)
                              : StateTreeInstanceDefaults::Of(instance);
}

Result<UniquePtr<StateTreeRuntimeNode>>
ProbeEvaluator::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    return context.MakeNode<ProbeEvaluatorRuntime>(*this);
}

StateTreeInstanceDefaults ProbeEvaluator::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

Result<UniquePtr<StateTreeRuntimeNode>>
ProbeFunction::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    return context.MakeNode<ProbeFunctionRuntime>(*this);
}

StateTreeInstanceDefaults ProbeFunction::InstanceDefaults() const noexcept {
    return defaults.IsEmpty() ? StateTreeInstanceDefaults::Of(instance) : defaults;
}

ProbeTaskRuntime::ProbeTaskRuntime(const ProbeTask& source) noexcept
    : log_(source.log), live_(source.liveCounter), enterResult_(source.enterResult),
      tickResult_(source.tickResult), ticksBeforeResult_(source.ticksBeforeResult),
      stopIn_(source.stopIn), stopStatus_(source.stopStatus), restartIn_(source.restartIn),
      restartSplit_(source.restartSplit), finishIn_(source.finishIn),
      finishType_(source.finishType), finishTwice_(source.finishTwice),
      finishSecondType_(source.finishSecondType), requestIn_(source.requestIn),
      requestPriority_(source.requestPriority), requestFallback_(source.requestFallback),
      requestCount_(source.requestCount), freshContext_(source.freshContext),
      requestTarget_(source.requestTarget), finishOther_(source.finishOther),
      newGlobalParameters_(source.newGlobalParameters), callback_(source.callback) {
    shouldCallTick_ = source.shouldCallTick;
    shouldCallTickOnlyOnEvents_ = source.shouldCallTickOnlyOnEvents;
    shouldStateChangeOnReselect_ = source.shouldStateChangeOnReselect;
    shouldAffectTransitions_ = source.shouldAffectTransitions;
    shouldCopyBoundPropertiesOnTick_ = source.shouldCopyBoundPropertiesOnTick;
    shouldCopyBoundPropertiesOnExitState_ = source.shouldCopyBoundPropertiesOnExitState;
    ProbeCountLive(live_, 1);
    if (source.publishSelf != nullptr) {
        *source.publishSelf = this;
    }
}

ProbeTaskRuntime::~ProbeTaskRuntime() noexcept {
    ProbeCountLive(live_, -1);
}

void ProbeTaskRuntime::FinishAt(StateTreeExecutionContext& context) const noexcept {
    const StateTreeRuntimeTask& task = finishOther_ != nullptr ? **finishOther_ : *this;
    context.FinishTask(task, finishType_);
    if (finishTwice_) {
        context.FinishTask(task, finishSecondType_);
    }
}

void ProbeTaskRuntime::RequestAt(StateTreeExecutionContext& context) const noexcept {
    const StateTreeStateHandle target =
        requestTarget_ != nullptr ? *requestTarget_ : StateTreeStateHandle{};
    for (int32 index = 0; index < requestCount_; ++index) {
        context.RequestTransition(target, requestPriority_, requestFallback_);
    }
}

void ProbeTaskRuntime::Notify(StateTreeExecutionContext& context, TestCall call) const noexcept {
    if (callback_ != nullptr) {
        callback_->Call(context, *this, call);
    }
}

void ProbeTaskRuntime::ActAt(StateTreeExecutionContext& context,
                             ProbeStopPoint point) const noexcept {
    if (finishIn_ == point || requestIn_ == point) {
        // 새 문맥은 같은 실행 상태를 빌리지만 지금 노드·지금 상태 마커가 없다(5.6절).
        StateTreeExecutionContext fresh(context.InstanceData());
        StateTreeExecutionContext& target = freshContext_ ? fresh : context;
        if (finishIn_ == point) {
            FinishAt(target);
        }

        if (requestIn_ == point) {
            RequestAt(target);
        }
    }

    if (stopIn_ == point) {
        context.Stop(stopStatus_);
    }

    if (restartIn_ == point && restartSplit_) {
        const StateTreeRunStatus updated = context.TickUpdateTasks(0.0f);
        ProbeRecord(log_, *this, TestCall::ReentrantTick, StateTreeStateChangeType::None,
                    StateTreeStateHandle{}, updated, 0);
        const StateTreeRunStatus triggered = context.TickTriggerTransitions();
        ProbeRecord(log_, *this, TestCall::ReentrantTick, StateTreeStateChangeType::None,
                    StateTreeStateHandle{}, triggered, 0);
    } else if (restartIn_ == point) {
        const StateTreeRunStatus started = context.Start();
        ProbeRecord(log_, *this, TestCall::ReentrantStart, StateTreeStateChangeType::None,
                    StateTreeStateHandle{}, started, 0);
        const StateTreeRunStatus ticked = context.Tick(0.0f);
        ProbeRecord(log_, *this, TestCall::ReentrantTick, StateTreeStateChangeType::None,
                    StateTreeStateHandle{}, ticked, 0);
    }
}

StateTreeRunStatus
ProbeTaskRuntime::EnterState(StateTreeExecutionContext& context,
                             const StateTreeTransitionResult& transition) const noexcept {
    ProbeCountRuntime(context, *this);
    auto* instance = context.InstanceDataAs<TestTaskInstanceData>(*this);
    ProbeRecord(log_, *this, TestCall::EnterState, transition.changeType, transition.currentState,
                transition.currentRunStatus, instance->value, transition.targetState);
    instance->result = instance->value + TestOutputOffset;
    ProbeSetGlobals(context, newGlobalParameters_);
    Notify(context, TestCall::EnterState);
    ActAt(context, ProbeStopPoint::EnterState);
    return enterResult_;
}

void ProbeTaskRuntime::ExitState(StateTreeExecutionContext& context,
                                 const StateTreeTransitionResult& transition) const noexcept {
    ProbeCountRuntime(context, *this);
    auto* instance = context.InstanceDataAs<TestTaskInstanceData>(*this);
    ProbeRecord(log_, *this, TestCall::ExitState, transition.changeType, transition.currentState,
                transition.currentRunStatus, instance->value, transition.targetState);
    instance->result = instance->value + TestOutputOffset;
    Notify(context, TestCall::ExitState);
    ActAt(context, ProbeStopPoint::ExitState);
}

void ProbeTaskRuntime::StateCompleted(
    StateTreeExecutionContext& context, StateTreeRunStatus completionStatus,
    const StateTreeActiveStates& completedActiveStates) const noexcept {
    const StateTreeStateHandle leaf = completedActiveStates.IsEmpty()
                                          ? StateTreeStateHandle{}
                                          : completedActiveStates.Last().state;
    ProbeRecord(log_, *this, TestCall::StateCompleted, StateTreeStateChangeType::None, leaf,
                completionStatus, static_cast<int32>(completedActiveStates.Num()));
    ActAt(context, ProbeStopPoint::StateCompleted);
}

StateTreeRunStatus ProbeTaskRuntime::Tick(StateTreeExecutionContext& context,
                                          float deltaTime) const noexcept {
    ProbeCountRuntime(context, *this);
    static_cast<void>(deltaTime);
    auto* instance = context.InstanceDataAs<TestTaskInstanceData>(*this);
    ++instance->value;
    ProbeRecord(log_, *this, TestCall::Tick, StateTreeStateChangeType::None, StateTreeStateHandle{},
                StateTreeRunStatus::Unset, instance->value);
    instance->result = instance->value + TestOutputOffset;
    Notify(context, TestCall::Tick);
    ActAt(context, ProbeStopPoint::Tick);
    return instance->value > ticksBeforeResult_ ? tickResult_ : StateTreeRunStatus::Running;
}

void ProbeTaskRuntime::TriggerTransitions(StateTreeExecutionContext& context) const noexcept {
    const auto* instance = context.InstanceDataAs<TestTaskInstanceData>(*this);
    ProbeRecord(log_, *this, TestCall::TriggerTransitions, StateTreeStateChangeType::None,
                StateTreeStateHandle{}, StateTreeRunStatus::Unset, instance->value);
    Notify(context, TestCall::TriggerTransitions);
    ActAt(context, ProbeStopPoint::TriggerTransitions);
}

ProbeConditionRuntime::ProbeConditionRuntime(const ProbeCondition& source) noexcept
    : log_(source.log), live_(source.liveCounter), resultSource_(source.resultSource),
      result_(source.result), compareValue_(source.compareValue),
      expectedValue_(source.expectedValue), allocating_(source.allocatingInstance),
      requestInTest_(source.requestInTest), requestFresh_(source.requestFresh),
      requestTarget_(source.requestTarget), newGlobalParameters_(source.newGlobalParameters) {
    shouldCallStateChangeEvents_ = source.stateChangeEvents;
    shouldStateChangeOnReselect_ = source.shouldStateChangeOnReselect;
    ProbeCountLive(live_, 1);
}

ProbeConditionRuntime::~ProbeConditionRuntime() noexcept {
    ProbeCountLive(live_, -1);
}

int32* ProbeConditionRuntime::InstanceValue(StateTreeExecutionContext& context) const noexcept {
    if (allocating_) {
        return &context.InstanceDataAs<ProbeAllocatingInstanceData>(*this)->value;
    }

    return &context.InstanceDataAs<TestTaskInstanceData>(*this)->value;
}

bool ProbeConditionRuntime::TestCondition(StateTreeExecutionContext& context) const noexcept {
    ProbeCountRuntime(context, *this);
    // 평가 범위 instance는 평가마다 기본값이다 — 기록 뒤 값을 바꿔 다음 평가가 새 값인지 본다.
    int32* value = InstanceValue(context);
    const bool expected = *value == expectedValue_;
    ProbeRecord(log_, *this, TestCall::TestCondition, StateTreeStateChangeType::None,
                StateTreeStateHandle{}, StateTreeRunStatus::Unset, *value);
    *value += 1000;
    ProbeSetGlobals(context, newGlobalParameters_);
    if (requestInTest_) {
        const StateTreeStateHandle target =
            requestTarget_ != nullptr ? *requestTarget_ : StateTreeStateHandle{};
        if (requestFresh_) {
            StateTreeExecutionContext fresh(context.InstanceData());
            fresh.RequestTransition(target);
        } else {
            context.RequestTransition(target);
        }
    }

    if (compareValue_) {
        return expected;
    }

    return resultSource_ != nullptr ? *resultSource_ : result_;
}

void ProbeConditionRuntime::EnterState(StateTreeExecutionContext& context,
                                       const StateTreeTransitionResult& transition) const noexcept {
    ProbeRecord(log_, *this, TestCall::EnterState, transition.changeType, transition.currentState,
                transition.currentRunStatus, *InstanceValue(context));
}

void ProbeConditionRuntime::ExitState(StateTreeExecutionContext& context,
                                      const StateTreeTransitionResult& transition) const noexcept {
    ProbeRecord(log_, *this, TestCall::ExitState, transition.changeType, transition.currentState,
                transition.currentRunStatus, *InstanceValue(context));
}

void ProbeConditionRuntime::StateCompleted(
    StateTreeExecutionContext& context, StateTreeRunStatus completionStatus,
    const StateTreeActiveStates& completedActiveStates) const noexcept {
    const int32 value = *InstanceValue(context);
    const StateTreeStateHandle leaf = completedActiveStates.IsEmpty()
                                          ? StateTreeStateHandle{}
                                          : completedActiveStates.Last().state;
    ProbeRecord(log_, *this, TestCall::StateCompleted, StateTreeStateChangeType::None, leaf,
                completionStatus, value);
}

ProbeConsiderationRuntime::ProbeConsiderationRuntime(const ProbeConsideration& source) noexcept
    : log_(source.log), live_(source.liveCounter), callback_(source.callback), score_(source.score),
      scoreFromValue_(source.scoreFromValue), allocating_(source.allocatingInstance) {
    ProbeCountLive(live_, 1);
}

ProbeConsiderationRuntime::~ProbeConsiderationRuntime() noexcept {
    ProbeCountLive(live_, -1);
}

float ProbeConsiderationRuntime::Score(StateTreeExecutionContext& context) const noexcept {
    ProbeCountRuntime(context, *this);
    int32& value = allocating_ ? context.InstanceDataAs<ProbeAllocatingInstanceData>(*this)->value
                               : context.InstanceDataAs<TestTaskInstanceData>(*this)->value;
    const float fromValue = static_cast<float>(value) / ProbeScorePercent;
    ProbeRecord(log_, *this, TestCall::Score, StateTreeStateChangeType::None,
                StateTreeStateHandle{}, StateTreeRunStatus::Unset, value);
    // 다음 평가가 다시 기본값인지 보려고 바꾼다.
    value += 1000;
    if (callback_ != nullptr) {
        callback_->Call(context, *this, TestCall::Score);
    }

    return scoreFromValue_ ? fromValue : score_;
}

ProbeFunctionRuntime::ProbeFunctionRuntime(const ProbeFunction& source) noexcept
    : log_(source.log), live_(source.liveCounter), callback_(source.callback),
      computes_(source.defaults.IsEmpty()) {
    ProbeCountLive(live_, 1);
}

ProbeFunctionRuntime::~ProbeFunctionRuntime() noexcept {
    ProbeCountLive(live_, -1);
}

void ProbeFunctionRuntime::Execute(StateTreeExecutionContext& context) const noexcept {
    ProbeCountRuntime(context, *this);
    int32 result = 0;
    if (computes_) {
        ProbeFunctionInstanceData& data = *context.InstanceDataAs<ProbeFunctionInstanceData>(*this);
        data.result += data.left * ProbeFunctionScale + data.right;
        result = data.result;
    }

    ProbeRecord(log_, *this, TestCall::Execute, StateTreeStateChangeType::None,
                StateTreeStateHandle{}, StateTreeRunStatus::Unset, result);
    if (callback_ != nullptr) {
        callback_->Call(context, *this, TestCall::Execute);
    }
}

ProbeEvaluatorRuntime::ProbeEvaluatorRuntime(const ProbeEvaluator& source) noexcept
    : log_(source.log), live_(source.liveCounter),
      newGlobalParameters_(source.newGlobalParameters) {
    ProbeCountLive(live_, 1);
}

ProbeEvaluatorRuntime::~ProbeEvaluatorRuntime() noexcept {
    ProbeCountLive(live_, -1);
}

void ProbeEvaluatorRuntime::TreeStart(StateTreeExecutionContext& context) const noexcept {
    ProbeCountRuntime(context, *this);
    auto* instance = context.InstanceDataAs<TestTaskInstanceData>(*this);
    ProbeRecord(log_, *this, TestCall::TreeStart, StateTreeStateChangeType::None,
                StateTreeStateHandle{}, StateTreeRunStatus::Unset, instance->value);
    instance->result = instance->value + TestOutputOffset;
    ProbeSetGlobals(context, newGlobalParameters_);
}

void ProbeEvaluatorRuntime::TreeStop(StateTreeExecutionContext& context) const noexcept {
    ProbeCountRuntime(context, *this);
    auto* instance = context.InstanceDataAs<TestTaskInstanceData>(*this);
    ProbeRecord(log_, *this, TestCall::TreeStop, StateTreeStateChangeType::None,
                StateTreeStateHandle{}, StateTreeRunStatus::Unset, instance->value);
    instance->result = instance->value + TestOutputOffset;
}

void ProbeEvaluatorRuntime::Tick(StateTreeExecutionContext& context,
                                 float deltaTime) const noexcept {
    ProbeCountRuntime(context, *this);
    static_cast<void>(deltaTime);
    auto* instance = context.InstanceDataAs<TestTaskInstanceData>(*this);
    ++instance->value;
    ProbeRecord(log_, *this, TestCall::Tick, StateTreeStateChangeType::None, StateTreeStateHandle{},
                StateTreeRunStatus::Unset, instance->value);
    instance->result = instance->value + TestOutputOffset;
}

} // namespace rocks::state_tree_fixture
