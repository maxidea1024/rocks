#include "../StateTreeLog.h"
#include "StateTreeComparison.h"
#include "StateTreeValueCondition.h"

#include <StateTree/Conditions/StateTreeCompareBoolCondition.h>
#include <StateTree/Conditions/StateTreeCompareBoolConditionInstanceData.generated.h>
#include <StateTree/Conditions/StateTreeCompareDistanceCondition.h>
#include <StateTree/Conditions/StateTreeCompareDistanceConditionInstanceData.generated.h>
#include <StateTree/Conditions/StateTreeCompareFloatCondition.h>
#include <StateTree/Conditions/StateTreeCompareFloatConditionInstanceData.generated.h>
#include <StateTree/Conditions/StateTreeCompareIntCondition.h>
#include <StateTree/Conditions/StateTreeCompareIntConditionInstanceData.generated.h>
#include <StateTree/Conditions/StateTreeCompareNameCondition.h>
#include <StateTree/Conditions/StateTreeCompareNameConditionInstanceData.generated.h>
#include <StateTree/Conditions/StateTreeRandomCondition.h>
#include <StateTree/Conditions/StateTreeRandomConditionInstanceData.generated.h>

// 비교·난수 condition이다(UE StateTreeCommonConditions.cpp — Docs/Design/StateTree 11.3절).
namespace rocks {

namespace {

// 저장된 연산자가 목록에 있는지다. 없으면 까닭을 알린다(노드 만들기 실패는 컴파일이 이어서 알린다).
bool CheckComparison(const StateTreeBuildContext& context,
                     StateTreeComparisonOperator comparison) noexcept {
    if (StateTreeIsKnown(comparison)) {
        return true;
    }

    Log::Error(LogStateTree,
               "State Tree ({Asset}) node ({Node}) has an unknown comparison operator",
               context.TreeName(), context.NodeName());
    return false;
}

} // namespace

Result<UniquePtr<StateTreeRuntimeNode>>
StateTreeCompareIntCondition::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    if (!CheckComparison(context, comparison)) {
        return Result<UniquePtr<StateTreeRuntimeNode>>::Failure(ErrorCode::InvalidArgument);
    }

    return MakeStateTreeValueCondition<StateTreeCompareIntConditionInstanceData>(
        context,
        [inverted = invert, by = comparison](const StateTreeCompareIntConditionInstanceData& data,
                                             StateTreeExecutionContext&) noexcept {
            return StateTreeCompare(data.left, data.right, by) != inverted;
        });
}

Result<UniquePtr<StateTreeRuntimeNode>>
StateTreeCompareFloatCondition::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    if (!CheckComparison(context, comparison)) {
        return Result<UniquePtr<StateTreeRuntimeNode>>::Failure(ErrorCode::InvalidArgument);
    }

    return MakeStateTreeValueCondition<StateTreeCompareFloatConditionInstanceData>(
        context,
        [inverted = invert, by = comparison](const StateTreeCompareFloatConditionInstanceData& data,
                                             StateTreeExecutionContext&) noexcept {
            return StateTreeCompare(data.left, data.right, by) != inverted;
        });
}

Result<UniquePtr<StateTreeRuntimeNode>>
StateTreeCompareBoolCondition::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    return MakeStateTreeValueCondition<StateTreeCompareBoolConditionInstanceData>(
        context, [inverted = invert](const StateTreeCompareBoolConditionInstanceData& data,
                                     StateTreeExecutionContext&) noexcept {
            return (data.left == data.right) != inverted;
        });
}

Result<UniquePtr<StateTreeRuntimeNode>>
StateTreeCompareNameCondition::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    return MakeStateTreeValueCondition<StateTreeCompareNameConditionInstanceData>(
        context, [inverted = invert](const StateTreeCompareNameConditionInstanceData& data,
                                     StateTreeExecutionContext&) noexcept {
            return (data.left == data.right) != inverted;
        });
}

Result<UniquePtr<StateTreeRuntimeNode>> StateTreeCompareDistanceCondition::CreateRuntimeNode(
    StateTreeBuildContext& context) const noexcept {
    if (!CheckComparison(context, comparison)) {
        return Result<UniquePtr<StateTreeRuntimeNode>>::Failure(ErrorCode::InvalidArgument);
    }

    return MakeStateTreeValueCondition<StateTreeCompareDistanceConditionInstanceData>(
        context, [inverted = invert,
                  by = comparison](const StateTreeCompareDistanceConditionInstanceData& data,
                                   StateTreeExecutionContext&) noexcept {
            return StateTreeCompare((data.target - data.source).LengthSquared(),
                                    data.distance * data.distance, by) != inverted;
        });
}

Result<UniquePtr<StateTreeRuntimeNode>>
StateTreeRandomCondition::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    return MakeStateTreeValueCondition<StateTreeRandomConditionInstanceData>(
        context, [](const StateTreeRandomConditionInstanceData& data,
                    StateTreeExecutionContext& execution) noexcept {
            return execution.Random().NextFloat01() < data.threshold;
        });
}

StateTreeInstanceDefaults StateTreeCompareIntCondition::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

StateTreeInstanceDefaults StateTreeCompareFloatCondition::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

StateTreeInstanceDefaults StateTreeCompareBoolCondition::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

StateTreeInstanceDefaults StateTreeCompareNameCondition::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

StateTreeInstanceDefaults StateTreeCompareDistanceCondition::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

StateTreeInstanceDefaults StateTreeRandomCondition::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

} // namespace rocks
