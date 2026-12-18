#include "StateTreeExecutionCore.h"
#include "../StateTreeLog.h"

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

// frame이 없을 때의 빈 활성 경로다.
const StateTreeActiveStates StateTreeNoActiveStates{};

} // namespace

StateTreeRunStatus StateTreeExecutionContext::Start() noexcept {
    if (!StateTreeContextHasTemplate(data_)) {
        return StateTreeRunStatus::Failed;
    }

    return StateTreeExecutionCore(*this).Start();
}

StateTreeRunStatus StateTreeExecutionContext::Stop(StateTreeRunStatus completion) noexcept {
    if (!StateTreeContextHasTemplate(data_)) {
        return StateTreeRunStatus::Failed;
    }

    return StateTreeExecutionCore(*this).Stop(completion);
}

StateTreeRunStatus StateTreeExecutionContext::Tick(float deltaTime) noexcept {
    if (!StateTreeContextHasTemplate(data_)) {
        return StateTreeRunStatus::Failed;
    }

    return StateTreeExecutionCore(*this).Tick(deltaTime);
}

StateTreeRunStatus StateTreeExecutionContext::RunStatus() const noexcept {
    return data_.ExecutionState().treeRunStatus;
}

StateTreeRunStatus StateTreeExecutionContext::LastTickStatus() const noexcept {
    return data_.ExecutionState().lastTickStatus;
}

const StateTreeActiveStates& StateTreeExecutionContext::ActiveStates() const noexcept {
    const StateTreeExecutionState& state = data_.ExecutionState();
    return state.hasFrame ? state.frame.activeStates : StateTreeNoActiveStates;
}

const StateTreeTemplate* StateTreeExecutionContext::Template() const noexcept {
    return data_.Template();
}

void* StateTreeExecutionContext::InstanceDataOf(const StateTreeRuntimeNode& node) noexcept {
    if (data_.Template() == nullptr) {
        platform::Fatal("StateTreeExecutionContext::InstanceDataOf outside of a node callback");
    }

    TypeId type;
    return StateTreeExecutionCore(*this).NodeInstance(node, type);
}

void* StateTreeExecutionContext::InstanceDataOfType(const StateTreeRuntimeNode& node,
                                                    TypeId type) noexcept {
    if (data_.Template() == nullptr) {
        platform::Fatal("StateTreeExecutionContext::InstanceDataAs outside of a node callback");
    }

    TypeId actual;
    void* instance = StateTreeExecutionCore(*this).NodeInstance(node, actual);
    if (instance == nullptr || actual != type) {
        platform::Fatal("StateTreeExecutionContext::InstanceDataAs type does not match the node "
                        "instance");
    }

    return instance;
}

} // namespace rocks
