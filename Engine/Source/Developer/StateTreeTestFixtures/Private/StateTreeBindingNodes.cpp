#include <StateTree/StateTreeBuildContext.h>
#include <StateTreeTestFixtures/BindingCondition.h>
#include <StateTreeTestFixtures/BindingEvaluator.h>
#include <StateTreeTestFixtures/BindingTask.h>
#include <StateTreeTestFixtures/TestConditionRuntime.h>
#include <StateTreeTestFixtures/TestEvaluatorRuntime.h>
#include <StateTreeTestFixtures/TestTaskRuntime.h>

// property binding 시험 노드의 실행 노드와 instance 기본값이다(Docs/Design/StateTree 7.10절).
namespace rocks::state_tree_fixture {

Result<UniquePtr<StateTreeRuntimeNode>>
BindingTask::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    return context.MakeNode<TestTaskRuntime>(liveCounter);
}

StateTreeInstanceDefaults BindingTask::InstanceDefaults() const noexcept {
    return defaults;
}

Result<UniquePtr<StateTreeRuntimeNode>>
BindingCondition::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    return context.MakeNode<TestConditionRuntime>(liveCounter, false);
}

StateTreeInstanceDefaults BindingCondition::InstanceDefaults() const noexcept {
    return defaults;
}

Result<UniquePtr<StateTreeRuntimeNode>>
BindingEvaluator::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    return context.MakeNode<TestEvaluatorRuntime>(liveCounter);
}

StateTreeInstanceDefaults BindingEvaluator::InstanceDefaults() const noexcept {
    return defaults;
}

} // namespace rocks::state_tree_fixture
