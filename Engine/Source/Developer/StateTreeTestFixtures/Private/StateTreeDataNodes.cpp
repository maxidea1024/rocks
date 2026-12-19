#include <StateTree/StateTreeBuildContext.h>
#include <StateTree/StateTreeLinker.h>
#include <StateTreeTestFixtures/TestExternalDataTask.h>
#include <StateTreeTestFixtures/TestExternalDataTaskRuntime.h>

// 외부 data 시험 task의 연결과 실행 노드다(Docs/Design/StateTree 6.7절).
namespace rocks::state_tree_fixture {

namespace {

// type이 있으면 연결한다. 실패면 ignore가 아닌 한 그 오류다(handle은 빈 채).
Result<void> LinkStateTreeTestData(StateTreeBuildContext& context, TypeId type,
                                   StateTreeExternalDataRequirement requirement, bool ignore,
                                   StateTreeExternalDataHandle& out) noexcept {
    if (type == TypeId{}) {
        return Result<void>::Success();
    }

    auto linked = context.Linker().LinkExternalData(type, requirement);
    if (linked) {
        out = linked.Value();
        return Result<void>::Success();
    }

    return ignore ? Result<void>::Success() : Result<void>::Failure(linked.Error());
}

} // namespace

Result<UniquePtr<StateTreeRuntimeNode>>
TestExternalDataTask::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    using Made = Result<UniquePtr<StateTreeRuntimeNode>>;
    StateTreeExternalDataHandle first;
    StateTreeExternalDataHandle second;
    auto linkedFirst =
        LinkStateTreeTestData(context, firstType, firstRequirement, ignoreLinkFailure, first);
    if (!linkedFirst) {
        return Made::Failure(linkedFirst.Error());
    }

    auto linkedSecond =
        LinkStateTreeTestData(context, secondType, secondRequirement, ignoreLinkFailure, second);
    if (!linkedSecond) {
        return Made::Failure(linkedSecond.Error());
    }

    return context.MakeNode<TestExternalDataTaskRuntime>(liveCounter, first, second, callback);
}

TestExternalDataTaskRuntime::TestExternalDataTaskRuntime(int32* live,
                                                         StateTreeExternalDataHandle first,
                                                         StateTreeExternalDataHandle second,
                                                         TestDataCallback* callback) noexcept
    : live_(live), first_(first), second_(second), callback_(callback) {
    if (live_ != nullptr) {
        ++*live_;
    }
}

TestExternalDataTaskRuntime::~TestExternalDataTaskRuntime() noexcept {
    if (live_ != nullptr) {
        --*live_;
    }
}

StateTreeRunStatus TestExternalDataTaskRuntime::EnterState(
    StateTreeExecutionContext& context,
    const StateTreeTransitionResult& transition) const noexcept {
    (void)transition;
    if (callback_ != nullptr) {
        callback_->Enter(context, first_, second_);
    }

    return StateTreeRunStatus::Running;
}

StateTreeRunStatus TestExternalDataTaskRuntime::Tick(StateTreeExecutionContext& context,
                                                     float deltaTime) const noexcept {
    (void)deltaTime;
    if (callback_ != nullptr) {
        callback_->Tick(context, first_, second_);
    }

    return StateTreeRunStatus::Running;
}

} // namespace rocks::state_tree_fixture
