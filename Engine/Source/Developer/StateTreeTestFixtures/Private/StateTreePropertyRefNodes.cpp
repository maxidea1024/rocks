#include <StateTree/StateTreeBuildContext.h>
#include <StateTreeTestFixtures/PropertyRefCondition.h>
#include <StateTreeTestFixtures/PropertyRefConditionRuntime.h>
#include <StateTreeTestFixtures/PropertyRefData.h>
#include <StateTreeTestFixtures/PropertyRefLine.generated.h>
#include <StateTreeTestFixtures/PropertyRefLine.h>
#include <StateTreeTestFixtures/PropertyRefRequiredData.generated.h>
#include <StateTreeTestFixtures/PropertyRefTask.h>
#include <StateTreeTestFixtures/PropertyRefTaskRuntime.h>
#include <StateTreeTestFixtures/TestContextEnum.generated.h>
#include <StateTreeTestFixtures/TestContextEnum.h>
#include <StateTreeTestFixtures/TestContextObject.generated.h>
#include <StateTreeTestFixtures/TestContextObject.h>
#include <StateTreeTestFixtures/TestContextValue.generated.h>
#include <StateTreeTestFixtures/TestContextValue.h>
#include <StateTreeTestFixtures/TestDerivedContextValue.generated.h>
#include <StateTreeTestFixtures/TestDerivedContextValue.h>

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Object/ObjectRefs.h>
#include <Object/SoftObjectRef.h>

// property ref 시험 노드와 instance data다(Docs/Design/StateTree 8.8절).
namespace rocks::state_tree_fixture {

PropertyRefData::PropertyRefData() noexcept
    : count(StateTreePropertyRef::ToOptional<int32>()),
      number(StateTreePropertyRef::ToOptional<int32, float>()),
      flag(StateTreePropertyRef::ToOptional<bool>()),
      mode(StateTreePropertyRef::ToOptional<TestContextEnum>()),
      text(StateTreePropertyRef::ToOptional<String>()),
      inner(StateTreePropertyRef::ToOptional<TestContextValue>()),
      derived(StateTreePropertyRef::ToOptional<TestDerivedContextValue>()),
      owner(StateTreePropertyRef::ToOptional<WeakObjectRef<TestContextObject>>()),
      softOwner(StateTreePropertyRef::ToOptional<SoftObjectRef<TestContextObject>>()),
      counts(StateTreePropertyRef::ToOptional<Array<int32>>()),
      modes(StateTreePropertyRef::ToOptional<Array<TestContextEnum>>()),
      labels(StateTreePropertyRef::ToOptional<Array<TestContextValue>>()),
      lines(StateTreePropertyRef::ToOptional<Array<PropertyRefLine>>()) {
}

Result<UniquePtr<StateTreeRuntimeNode>>
PropertyRefTask::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    return context.MakeNode<PropertyRefTaskRuntime>(liveCounter, callback);
}

StateTreeInstanceDefaults PropertyRefTask::InstanceDefaults() const noexcept {
    return defaults.IsEmpty() ? StateTreeInstanceDefaults::Of(saved) : defaults;
}

Result<UniquePtr<StateTreeRuntimeNode>>
PropertyRefCondition::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    return context.MakeNode<PropertyRefConditionRuntime>(liveCounter, callback);
}

StateTreeInstanceDefaults PropertyRefCondition::InstanceDefaults() const noexcept {
    return defaults;
}

PropertyRefTaskRuntime::PropertyRefTaskRuntime(int32* live, PropertyRefCallback* callback) noexcept
    : live_(live), callback_(callback) {
    if (live_ != nullptr) {
        ++*live_;
    }
}

PropertyRefTaskRuntime::~PropertyRefTaskRuntime() noexcept {
    if (live_ != nullptr) {
        --*live_;
    }
}

StateTreeRunStatus
PropertyRefTaskRuntime::EnterState(StateTreeExecutionContext& context,
                                   const StateTreeTransitionResult& transition) const noexcept {
    (void)transition;
    if (callback_ != nullptr) {
        callback_->Call(context, *this, TestCall::EnterState);
    }

    return StateTreeRunStatus::Running;
}

void PropertyRefTaskRuntime::ExitState(StateTreeExecutionContext& context,
                                       const StateTreeTransitionResult& transition) const noexcept {
    (void)transition;
    if (callback_ != nullptr) {
        callback_->Call(context, *this, TestCall::ExitState);
    }
}

StateTreeRunStatus PropertyRefTaskRuntime::Tick(StateTreeExecutionContext& context,
                                                float deltaTime) const noexcept {
    (void)deltaTime;
    if (callback_ != nullptr) {
        callback_->Call(context, *this, TestCall::Tick);
    }

    return StateTreeRunStatus::Running;
}

PropertyRefConditionRuntime::PropertyRefConditionRuntime(int32* live,
                                                         PropertyRefCallback* callback) noexcept
    : live_(live), callback_(callback) {
    if (live_ != nullptr) {
        ++*live_;
    }
}

PropertyRefConditionRuntime::~PropertyRefConditionRuntime() noexcept {
    if (live_ != nullptr) {
        --*live_;
    }
}

bool PropertyRefConditionRuntime::TestCondition(StateTreeExecutionContext& context) const noexcept {
    if (callback_ != nullptr) {
        callback_->Call(context, *this, TestCall::TestCondition);
    }

    return true;
}

} // namespace rocks::state_tree_fixture
