#include "StateTreeExecutionCore.h"
#include "../StateTreeLog.h"

#include <Platform/Atomics.h>
#include <Platform/Fatal.h>
#include <StateTree/Debugger/StateTreeDebugObserver.h>
#include <StateTree/Execution/StateTreeExecutionContext.h>
#include <StateTree/Execution/StateTreeObjectAccess.h>
#include <StateTree/StateTreeEvent.h>
#include <StateTree/StateTreeInstanceData.h>

// 실행 사건이다(UE StateTreeDebug.h의 매크로와 delegate — Docs/Design/StateTree 14장). 실행의
// 결과를 바꾸지 않는다.
namespace rocks {

namespace {

// 실행과 관찰자에 주는 번호다(0은 없음).
uint64 StateTreeLastDebugId = 0;

uint64 StateTreeNextDebugId() noexcept {
    return platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(&StateTreeLastDebugId,
                                                                    uint64{1}) +
           1;
}

} // namespace

void StateTreeInstanceData::SetDebugObserver(StateTreeDebugObserver* observer) noexcept {
    if (!StateTreeDebugEnabled) {
        return;
    }

    debugObserver_ = observer;
    debugObserverId_ = observer != nullptr ? StateTreeNextDebugId() : 0;
}

StateTreeDebugPhaseScope::StateTreeDebugPhaseScope(StateTreeExecutionCore& core,
                                                   StateTreeDebugPhase phase,
                                                   StateTreeStateHandle state) noexcept
    : state_(state), phase_(phase) {
    if (!core.IsDebugged()) {
        return;
    }

    core_ = &core;
    outer_ = core.data_.debugPhase_;
    templ_ = core.templ_;
    core.data_.debugPhase_ = this;
}

void StateTreeDebugPhaseScope::Close() noexcept {
    if (core_ == nullptr) {
        return;
    }

    StateTreeExecutionCore& core = *core_;
    core_ = nullptr;
    if (core.data_.debugPhase_ != this) {
        platform::Fatal("StateTree debug phases are closed out of order");
    }

    core.data_.debugPhase_ = outer_;
    if (!reported_) {
        return;
    }

    StateTreeDebugEvent event;
    event.kind = StateTreeDebugEventKind::Phase;
    event.type = StateTreeDebugEventType::Pop;
    event.phase = phase_;
    event.state = state_;
    event.templ = templ_;
    core.SendToObserver(core.data_, event);
}

void StateTreeExecutionCore::BeginDebugRun() noexcept {
    if (!StateTreeDebugEnabled) {
        return;
    }

    data_.debugId_ = StateTreeNextDebugId();
    data_.debugOwner_ = context_.objects_ != nullptr ? context_.objects_->Owner() : ObjectHandle{};
    if (IsDebugged()) {
        ReportPhases(nullptr);
    }
}

void StateTreeExecutionCore::EndDebugRun(StateTreeRunStatus status) noexcept {
    if (!StateTreeDebugEnabled || state_.hasFrame || data_.debugId_ == 0) {
        return;
    }

    if (IsDebugged()) {
        ReportActiveStates();
        StateTreeDebugEvent event;
        event.kind = StateTreeDebugEventKind::Instance;
        event.type = StateTreeDebugEventType::Pop;
        event.status = status;
        Report(event);
    }

    data_.debugId_ = 0;
    data_.debugAnnounced_ = 0;
}

void StateTreeExecutionCore::CheckDebugOwner() noexcept {
    if (!StateTreeDebugEnabled || data_.debugId_ == 0 || data_.debugOwnerReported_) {
        return;
    }

    const ObjectHandle owner =
        context_.objects_ != nullptr ? context_.objects_->Owner() : ObjectHandle{};
    if (owner == data_.debugOwner_) {
        return;
    }

    Log::Error(LogStateTree,
               "State Tree ({Asset}) is updated for a different owner than it was started for",
               data_.Template()->AssetName());
    data_.debugOwnerReported_ = true;
}

void StateTreeExecutionCore::ReportState(StateTreeDebugEventType type,
                                         StateTreeStateHandle state) noexcept {
    if (!IsDebugged()) {
        return;
    }

    StateTreeDebugEvent event;
    event.kind = StateTreeDebugEventKind::State;
    event.type = type;
    event.state = state;
    Report(event);
}

void StateTreeExecutionCore::ReportNode(StateTreeDebugEventKind kind, StateTreeDebugEventType type,
                                        StateTreeStateHandle state, uint32 nodeIndex,
                                        StateTreeRunStatus status, bool hasInstance) noexcept {
    if (!IsDebugged()) {
        return;
    }

    StateTreeDebugEvent event;
    event.kind = kind;
    event.type = type;
    event.status = status;
    event.state = state;
    event.node = StateTreeIndex16{static_cast<uint16>(nodeIndex)};
    const StateTreeRuntimeNode& node = templ_->Node(nodeIndex);
    const StateTreeDataHandle handle = node.InstanceDataHandle();
    if (!hasInstance) {
        // 값이 없다.
    } else if (handle.source == StateTreeDataSourceType::EvaluationScopeInstanceData) {
        event.instanceType =
            &templ_->InstanceTemplates()[node.InstanceTemplateIndex().value].Type();
        event.instanceValue = ScopeOf(node) + node.EvaluationScopeOffset();
    } else if (const StateTreeInstanceValue* const slot = data_.Slot(handle, *tree_);
               slot != nullptr && slot->Data() != nullptr) {
        event.instanceType = &slot->Type();
        event.instanceValue = slot->Data();
    }

    Report(event);
}

void StateTreeExecutionCore::ReportTransition(StateTreeDebugEventType type,
                                              StateTreeStateHandle source,
                                              StateTreeIndex16 transition,
                                              StateTreeStateHandle target,
                                              StateTreeTransitionPriority priority) noexcept {
    if (!IsDebugged()) {
        return;
    }

    StateTreeDebugEvent event;
    event.kind = StateTreeDebugEventKind::Transition;
    event.type = type;
    event.state = source;
    event.transition = transition;
    event.target = target;
    event.priority = priority;
    Report(event);
}

void StateTreeExecutionCore::ReportRequest(StateTreeStateHandle source,
                                           StateTreeIndex16 transition) noexcept {
    request_.index = transition;
    ReportTransition(StateTreeDebugEventType::Requesting, source, transition,
                     request_.transition.targetState, request_.transition.priority);
}

void StateTreeExecutionCore::ReportApplying() noexcept {
    if (!IsDebugged()) {
        return;
    }

    const StateTreeTransitionResult& transition = request_.transition;
    const StateTreeActiveStates& active = state_.activeStates;
    const uint32 source = active.IndexOfReverse(transition.sourceStateId);
    const TreeScope tree(*this, request_.tree);
    ReportTransition(StateTreeDebugEventType::Applying,
                     source < active.Num() ? active[source].state : StateTreeStateHandle::Invalid(),
                     request_.index, transition.targetState, transition.priority);
}

void StateTreeExecutionCore::ReportUtility(StateTreeStateHandle state, float score) noexcept {
    if (!IsDebugged()) {
        return;
    }

    StateTreeDebugEvent event;
    event.kind = StateTreeDebugEventKind::Utility;
    event.state = state;
    event.score = score;
    Report(event);
}

void StateTreeExecutionCore::ReportEvent(StateTreeDebugEventKind kind,
                                         const StateTreeEvent& sent) noexcept {
    // 돌고 있지 않은 tree에 보낸 event는 실행의 것이 아니다.
    if (!IsDebugged() || data_.debugId_ == 0) {
        return;
    }

    StateTreeDebugEvent event;
    event.kind = kind;
    event.event = &sent;
    Report(event);
}

bool StateTreeExecutionCore::ConsumeEvent(const StateTreeSharedEvent& event) noexcept {
    // event가 대기열의 자리일 수 있어 빼기 전에 쥔다.
    const StateTreeSharedEvent kept = event;
    if (!data_.Root().events_.Consume(kept)) {
        return false;
    }

    ReportEvent(StateTreeDebugEventKind::EventConsumed, *kept);
    return true;
}

void StateTreeExecutionCore::ReportActiveStates() noexcept {
    if (!IsDebugged()) {
        return;
    }

    StateTreeDebugEvent event;
    event.kind = StateTreeDebugEventKind::ActiveStates;
    Report(event);
}

void StateTreeExecutionCore::Report(StateTreeDebugEvent& event) noexcept {
    ReportPhases(data_.debugPhase_);
    event.templ = templ_;
    SendToObserver(data_, event);
}

void StateTreeExecutionCore::Announce(StateTreeInstanceData& data) noexcept {
    const uint64 observer = data.Root().debugObserverId_;
    if (data.debugAnnounced_ == observer) {
        return;
    }

    data.debugAnnounced_ = observer;
    StateTreeDebugEvent started;
    started.kind = StateTreeDebugEventKind::Instance;
    started.type = StateTreeDebugEventType::Push;
    started.templ = data.Template();
    SendToObserver(data, started);
    if (data.ExecutionState().activeStates.IsEmpty()) {
        return;
    }

    StateTreeDebugEvent active;
    active.kind = StateTreeDebugEventKind::ActiveStates;
    active.templ = data.Template();
    SendToObserver(data, active);
}

void StateTreeExecutionCore::ReportPhases(StateTreeDebugPhaseScope* scope) noexcept {
    if (data_.host_ != nullptr) {
        ReportHost(*data_.host_);
    }

    Announce(data_);
    ReportOpenPhases(scope);
}

void StateTreeExecutionCore::ReportHost(StateTreeInstanceData& host) noexcept {
    // 나란히 도는 tree의 사건은 그것을 부른 단계의 Push 뒤에 온다(여러 겹이면 바깥부터).
    if (StateTreeDebugPhaseScope* const caller = host.debugPhase_; caller != nullptr) {
        caller->core_->ReportPhases(caller);
        return;
    }

    // 갱신 밖에서 나온 사건은 부른 단계가 없다. host의 실행은 그래도 먼저 알린다.
    if (host.host_ != nullptr) {
        ReportHost(*host.host_);
    }

    if (host.debugId_ != 0) {
        Announce(host);
    }
}

void StateTreeExecutionCore::ReportOpenPhases(StateTreeDebugPhaseScope* scope) noexcept {
    if (scope == nullptr || scope->reported_) {
        return;
    }

    ReportOpenPhases(scope->outer_);
    scope->reported_ = true;
    StateTreeDebugEvent event;
    event.kind = StateTreeDebugEventKind::Phase;
    event.type = StateTreeDebugEventType::Push;
    event.phase = scope->phase_;
    event.state = scope->state_;
    event.templ = scope->templ_;
    SendToObserver(data_, event);
}

void StateTreeExecutionCore::SendToObserver(const StateTreeInstanceData& data,
                                            StateTreeDebugEvent& event) noexcept {
    event.instance = data.debugId_;
    event.host = data.host_ != nullptr ? data.host_->debugId_ : 0;
    event.worldTime = data.Root().debugWorldTime_;
    event.owner = data.debugOwner_;
    event.data = &data;
    debugObserver_->OnStateTreeEvent(event);
}

} // namespace rocks
