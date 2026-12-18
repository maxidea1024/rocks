#include <Object/ObjectRegistry.h>
#include <StateTree/Runtime/StateTreeRuntimeCondition.h>
#include <StateTree/Runtime/StateTreeRuntimeEvaluator.h>
#include <StateTree/Runtime/StateTreeRuntimeTask.h>
#include <StateTree/StateTreeBuildContext.h>

// 실행 노드 기반의 UE 기본 구현이다(Docs/Design/StateTree 3.6절): task EnterState·Tick은 Running,
// condition TestCondition은 거짓, 나머지는 아무것도 하지 않는다.
namespace rocks {

StateTreeRuntimeNode::~StateTreeRuntimeNode() noexcept = default;

StateTreeRuntimeTask::~StateTreeRuntimeTask() noexcept = default;

StateTreeRunStatus StateTreeRuntimeTask::EnterState() const noexcept {
    return StateTreeRunStatus::Running;
}

void StateTreeRuntimeTask::ExitState() const noexcept {
}

void StateTreeRuntimeTask::StateCompleted() const noexcept {
}

StateTreeRunStatus StateTreeRuntimeTask::Tick() const noexcept {
    return StateTreeRunStatus::Running;
}

void StateTreeRuntimeTask::TriggerTransitions() const noexcept {
}

StateTreeRuntimeCondition::~StateTreeRuntimeCondition() noexcept = default;

bool StateTreeRuntimeCondition::TestCondition() const noexcept {
    return false;
}

StateTreeRuntimeEvaluator::~StateTreeRuntimeEvaluator() noexcept = default;

void StateTreeRuntimeEvaluator::TreeStart() const noexcept {
}

void StateTreeRuntimeEvaluator::TreeStop() const noexcept {
}

void StateTreeRuntimeEvaluator::Tick() const noexcept {
}

TypeRegistry& StateTreeBuildContext::Types() const noexcept {
    return assets_.Types();
}

} // namespace rocks
