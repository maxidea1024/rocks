#include "StateTreeActiveCoreScope.h"
#include "StateTreeExecutionCore.h"
#include "../StateTreeLog.h"

#include <Core/Move.h>
#include <Platform/Fatal.h>
#include <StateTree/Execution/StateTreeExecutionContext.h>
#include <StateTree/StateTreeInstanceData.h>

// 실행 문맥 공개 API다(Docs/Design/StateTree 4.2절). 실행은 StateTreeExecutionCore가 한다.
namespace rocks {

namespace {

// template 없는 data로 부른 실행 함수의 Warning이다(4.5절 1).
bool StateTreeContextHasTemplate(const StateTreeInstanceData& data) noexcept {
    if (data.Template() != nullptr) {
        return true;
    }

    Log::Warning(LogStateTree, "State Tree execution context has no template");
    return false;
}

} // namespace

StateTreeRunStatus StateTreeExecutionContext::Start() noexcept {
    return Start(StateTreeStartParameters{});
}

StateTreeRunStatus
StateTreeExecutionContext::Start(const StateTreeStartParameters& parameters) noexcept {
    if (!StateTreeContextHasTemplate(data_)) {
        return StateTreeRunStatus::Failed;
    }

    StateTreeExecutionCore core(*this);
    const StateTreeActiveCoreScope scope(core_, core);
    return core.Start(parameters);
}

StateTreeRunStatus StateTreeExecutionContext::Stop(StateTreeRunStatus completion) noexcept {
    if (!StateTreeContextHasTemplate(data_)) {
        return StateTreeRunStatus::Failed;
    }

    StateTreeExecutionCore core(*this);
    const StateTreeActiveCoreScope scope(core_, core);
    return core.Stop(completion);
}

Result<void>
StateTreeExecutionContext::SetGlobalParameters(const PropertyBag& parameters) noexcept {
    const StateTreeTemplate* templ = data_.Template();
    // 실행 상태가 아니라 frame으로 본다: 전역 노드 시작 중에는 아직 Running이 아니지만 그때 바꾼
    // 값을 첫 선택이 쓴다(8.5절).
    if (templ == nullptr || !data_.ExecutionState().hasFrame) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (parameters.Layout() != templ->DefaultParameters().Layout()) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    auto copy = parameters.TryClone(data_.allocator_);
    if (!copy) {
        return Result<void>::Failure(copy.Error());
    }

    data_.globalParameters_ = Move(copy.Value());
    return Result<void>::Success();
}

StateTreeRunStatus StateTreeExecutionContext::Tick(float deltaTime) noexcept {
    if (!StateTreeContextHasTemplate(data_)) {
        return StateTreeRunStatus::Failed;
    }

    StateTreeExecutionCore core(*this);
    const StateTreeActiveCoreScope scope(core_, core);
    return core.Tick(deltaTime);
}

StateTreeRunStatus StateTreeExecutionContext::TickUpdateTasks(float deltaTime) noexcept {
    if (!StateTreeContextHasTemplate(data_)) {
        return StateTreeRunStatus::Failed;
    }

    StateTreeExecutionCore core(*this);
    const StateTreeActiveCoreScope scope(core_, core);
    return core.TickUpdateTasks(deltaTime);
}

StateTreeRunStatus StateTreeExecutionContext::TickTriggerTransitions() noexcept {
    if (!StateTreeContextHasTemplate(data_)) {
        return StateTreeRunStatus::Failed;
    }

    StateTreeExecutionCore core(*this);
    const StateTreeActiveCoreScope scope(core_, core);
    return core.TickTriggerTransitions();
}

void StateTreeExecutionContext::RequestTransition(
    const StateTreeTransitionRequest& request) noexcept {
    if (!StateTreeContextHasTemplate(data_)) {
        return;
    }

    // 호출 중이면 그 핵심(바로 처리 마커)을, 아니면 대기열만 쓰는 임시 핵심을 쓴다.
    if (core_ != nullptr) {
        core_->RequestTransitionFromContext(request);
        return;
    }

    StateTreeExecutionCore(*this).RequestTransitionFromContext(request);
}

void StateTreeExecutionContext::RequestTransition(StateTreeStateHandle target,
                                                  StateTreeTransitionPriority priority,
                                                  StateTreeSelectionFallback fallback) noexcept {
    RequestTransition(StateTreeTransitionRequest{target, priority, fallback});
}

void StateTreeExecutionContext::FinishTask(const StateTreeRuntimeTask& task,
                                           StateTreeFinishTaskType type) noexcept {
    if (!StateTreeContextHasTemplate(data_)) {
        return;
    }

    // 지금 tree는 콜백을 부른 핵심만 안다. 콜백 밖이면 임시 핵심이 Error를 알린다.
    if (StateTreeExecutionCore* const core = CallbackCore(); core != nullptr) {
        core->FinishTask(task, type);
        return;
    }

    StateTreeExecutionCore(*this).FinishTask(task, type);
}

RandomStream& StateTreeExecutionContext::Random() noexcept {
    return data_.state_.random;
}

StateTreeRunStatus StateTreeExecutionContext::RunStatus() const noexcept {
    return data_.ExecutionState().treeRunStatus;
}

StateTreeRunStatus StateTreeExecutionContext::LastTickStatus() const noexcept {
    return data_.ExecutionState().lastTickStatus;
}

const StateTreeActiveStates& StateTreeExecutionContext::ActiveStates() const noexcept {
    return data_.ExecutionState().activeStates;
}

const StateTreeTemplate* StateTreeExecutionContext::Template() const noexcept {
    return data_.Template();
}

void* StateTreeExecutionContext::InstanceDataOf(const StateTreeRuntimeNode& node) noexcept {
    // 함수 instance의 자리는 지금 도는 핵심만 안다(10.7절).
    StateTreeExecutionCore* const core = CallbackCore();
    if (core == nullptr) {
        platform::Fatal("StateTreeExecutionContext::InstanceDataOf outside of a node callback");
    }

    TypeId type;
    return core->NodeInstance(node, type);
}

void* StateTreeExecutionContext::InstanceDataOfType(const StateTreeRuntimeNode& node,
                                                    TypeId type) noexcept {
    StateTreeExecutionCore* const core = CallbackCore();
    if (core == nullptr) {
        platform::Fatal("StateTreeExecutionContext::InstanceDataAs outside of a node callback");
    }

    TypeId actual;
    void* instance = core->NodeInstance(node, actual);
    if (instance == nullptr || actual != type) {
        platform::Fatal("StateTreeExecutionContext::InstanceDataAs type does not match the node "
                        "instance");
    }

    return instance;
}

void* StateTreeExecutionContext::ExecutionRuntimeDataOf(const StateTreeRuntimeNode& node) noexcept {
    StateTreeExecutionCore* const core = CallbackCore();
    if (core == nullptr || currentNode_ != &node) {
        platform::Fatal("StateTreeExecutionContext::ExecutionRuntimeDataOf outside of that node's "
                        "callback");
    }

    StateTreeInstanceValue* const value = core->ExecutionRuntime(node.ExecutionRuntimeIndex());
    return value != nullptr ? value->Data() : nullptr;
}

void* StateTreeExecutionContext::ExecutionRuntimeDataOfType(const StateTreeRuntimeNode& node,
                                                            TypeId type) noexcept {
    void* const value = ExecutionRuntimeDataOf(node);
    if (value == nullptr ||
        core_->ExecutionRuntime(node.ExecutionRuntimeIndex())->Type().Id() != type) {
        platform::Fatal("StateTreeExecutionContext::ExecutionRuntimeDataAs type does not match the "
                        "node execution runtime data");
    }

    return value;
}

} // namespace rocks
