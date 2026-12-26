#include <StateTree/StateTreeBuildContext.h>
#include <StateTreeTestFixtures/TestCondition.h>
#include <StateTreeTestFixtures/TestConditionRuntime.h>
#include <StateTreeTestFixtures/TestEvaluator.h>
#include <StateTreeTestFixtures/TestEvaluatorNoInstance.h>
#include <StateTreeTestFixtures/TestEvaluatorRuntime.h>
#include <StateTreeTestFixtures/ProbeExecutionRuntimeData.generated.h>
#include <StateTreeTestFixtures/TestStrongInstanceData.generated.h>
#include <StateTreeTestFixtures/TestStrongTask.h>
#include <StateTreeTestFixtures/TestStateTask.h>
#include <StateTreeTestFixtures/TestTaskInstanceData.generated.h>
#include <StateTreeTestFixtures/TestTaskNoInstance.h>
#include <StateTreeTestFixtures/TestTaskRuntime.h>

// StateTree 시험 노드의 실행 노드 만들기와 instance 기본값이다(Docs/Design/StateTree 3.10절).
// InstanceDefaults는 instance struct의 생성 헤더가 필요해 번역 단위에 둔다.
namespace rocks::state_tree_fixture {

namespace {

// 시험 노드 공통 선택(만들기 실패·빈 포인터·다른 종류)을 따른다. 다른 종류는 Wrong 실행 노드다.
template <class Runtime, class Wrong, class Node, class... Args>
Result<UniquePtr<StateTreeRuntimeNode>>
MakeStateTreeTestRuntime(const Node& node, StateTreeBuildContext& context, Args... args) noexcept {
    if (node.failCreate) {
        return Result<UniquePtr<StateTreeRuntimeNode>>::Failure(ErrorCode::InvalidArgument);
    }

    if (node.returnNull) {
        return Result<UniquePtr<StateTreeRuntimeNode>>::Success(UniquePtr<StateTreeRuntimeNode>());
    }

    if (node.wrongKind) {
        return context.MakeNode<Wrong>(node.liveCounter);
    }

    return context.MakeNode<Runtime>(node.liveCounter, args...);
}

} // namespace

Result<UniquePtr<StateTreeRuntimeNode>>
TestStateTask::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    return MakeStateTreeTestRuntime<TestTaskRuntime, TestEvaluatorRuntime>(*this, context);
}

StateTreeInstanceDefaults TestStateTask::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

StateTreeInstanceDefaults TestStateTask::ExecutionRuntimeDefaults() const noexcept {
    return hasRuntime ? StateTreeInstanceDefaults::Of(runtime) : StateTreeInstanceDefaults{};
}

Result<UniquePtr<StateTreeRuntimeNode>>
TestTaskNoInstance::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    return MakeStateTreeTestRuntime<TestTaskRuntime, TestEvaluatorRuntime>(*this, context);
}

Result<UniquePtr<StateTreeRuntimeNode>>
TestStrongTask::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    return MakeStateTreeTestRuntime<TestTaskRuntime, TestEvaluatorRuntime>(*this, context);
}

StateTreeInstanceDefaults TestStrongTask::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

Result<UniquePtr<StateTreeRuntimeNode>>
TestCondition::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    return MakeStateTreeTestRuntime<TestConditionRuntime, TestTaskRuntime>(*this, context,
                                                                           stateChangeEvents);
}

StateTreeInstanceDefaults TestCondition::InstanceDefaults() const noexcept {
    return hasInstance ? StateTreeInstanceDefaults::Of(instance) : StateTreeInstanceDefaults{};
}

Result<UniquePtr<StateTreeRuntimeNode>>
TestEvaluator::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    return MakeStateTreeTestRuntime<TestEvaluatorRuntime, TestTaskRuntime>(*this, context);
}

StateTreeInstanceDefaults TestEvaluator::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

Result<UniquePtr<StateTreeRuntimeNode>>
TestEvaluatorNoInstance::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    return MakeStateTreeTestRuntime<TestEvaluatorRuntime, TestTaskRuntime>(*this, context);
}

} // namespace rocks::state_tree_fixture
