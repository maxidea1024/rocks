#include "../StateTreeLog.h"
#include "StateTreeValueCondition.h"

#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>
#include <StateTree/Conditions/StateTreeObjectEqualsCondition.h>
#include <StateTree/Conditions/StateTreeObjectEqualsConditionInstanceData.generated.h>
#include <StateTree/Conditions/StateTreeObjectIsChildOfClassCondition.h>
#include <StateTree/Conditions/StateTreeObjectIsChildOfClassConditionInstanceData.generated.h>
#include <StateTree/Conditions/StateTreeObjectIsValidCondition.h>
#include <StateTree/Conditions/StateTreeObjectIsValidConditionInstanceData.generated.h>
#include <StateTree/Execution/StateTreeObjectAccess.h>

// 객체 condition이다(UE StateTreeObjectConditions.cpp — Docs/Design/StateTree 11.11절).
namespace rocks {

namespace {

// 빈 클래스도 받는다(결과가 늘 거짓이다 — UE와 같다). 등록된 클래스가 아니면 알린다.
bool CheckClass(const StateTreeBuildContext& context, const Guid& type) noexcept {
    if (type == Guid{}) {
        return true;
    }

    const auto lease = context.Types().AcquireReferenceTarget(type);
    if (lease && lease.Value().Kind() == TypeKind::Class) {
        return true;
    }

    Log::Error(LogStateTree,
               "State Tree ({Asset}) node ({Node}) class ({Id}) is not a registered class",
               context.TreeName(), context.NodeName(), type);
    return false;
}

} // namespace

Result<UniquePtr<StateTreeRuntimeNode>>
StateTreeObjectIsValidCondition::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    context.RequireObjectAccess();
    return MakeStateTreeValueCondition<StateTreeObjectIsValidConditionInstanceData>(
        context, [inverted = invert](const StateTreeObjectIsValidConditionInstanceData& data,
                                     StateTreeExecutionContext& execution) noexcept {
            return execution.ObjectAccess()->IsValid(data.object.Handle()) != inverted;
        });
}

Result<UniquePtr<StateTreeRuntimeNode>>
StateTreeObjectEqualsCondition::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    context.RequireObjectAccess();
    return MakeStateTreeValueCondition<StateTreeObjectEqualsConditionInstanceData>(
        context, [inverted = invert](const StateTreeObjectEqualsConditionInstanceData& data,
                                     StateTreeExecutionContext& execution) noexcept {
            return execution.ObjectAccess()->AreSame(data.left.Handle(), data.right.Handle()) !=
                   inverted;
        });
}

Result<UniquePtr<StateTreeRuntimeNode>> StateTreeObjectIsChildOfClassCondition::CreateRuntimeNode(
    StateTreeBuildContext& context) const noexcept {
    if (!CheckClass(context, instance.classType)) {
        return Result<UniquePtr<StateTreeRuntimeNode>>::Failure(ErrorCode::InvalidArgument);
    }

    context.RequireObjectAccess();
    return MakeStateTreeValueCondition<StateTreeObjectIsChildOfClassConditionInstanceData>(
        context, [inverted = invert](const StateTreeObjectIsChildOfClassConditionInstanceData& data,
                                     StateTreeExecutionContext& execution) noexcept {
            const bool derives =
                data.classType != Guid{} &&
                execution.ObjectAccess()->IsA(data.object.Handle(), data.classType);
            return derives != inverted;
        });
}

StateTreeInstanceDefaults StateTreeObjectIsValidCondition::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

StateTreeInstanceDefaults StateTreeObjectEqualsCondition::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

StateTreeInstanceDefaults
StateTreeObjectIsChildOfClassCondition::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

} // namespace rocks
