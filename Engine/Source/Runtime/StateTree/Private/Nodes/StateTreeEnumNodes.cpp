#include "../StateTreeEnumLabel.h"
#include "../StateTreeLog.h"
#include "StateTreeValueCondition.h"
#include "StateTreeValueConsideration.h"

#include <Core/Move.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>
#include <StateTree/Conditions/StateTreeCompareEnumCondition.h>
#include <StateTree/Conditions/StateTreeCompareEnumConditionInstanceData.generated.h>
#include <StateTree/Considerations/StateTreeEnumInputConsideration.h>
#include <StateTree/Considerations/StateTreeEnumInputConsiderationInstanceData.generated.h>

// enum condition·consideration이다(Docs/Design/StateTree 11.9절).
namespace rocks {

namespace {

// 노드가 쓰는 두 enum이 같고 등록됐는지다. 아니면 까닭을 알린다.
bool CheckEnum(const StateTreeBuildContext& context, const Guid& first,
               const Guid& second) noexcept {
    if (first != second) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) node ({Node}) mixes two enums ({First}) and ({Second})",
                   context.TreeName(), context.NodeName(),
                   StateTreeEnumLabel(context.Types(), context.NodeAllocator(), first).View(),
                   StateTreeEnumLabel(context.Types(), context.NodeAllocator(), second).View());
        return false;
    }

    if (context.Types().AcquireValueType(first, TypeKind::Enum)) {
        return true;
    }

    Log::Error(LogStateTree,
               "State Tree ({Asset}) node ({Node}) enum ({Id}) is not a registered enum",
               context.TreeName(), context.NodeName(), first);
    return false;
}

// 값마다 점수가 하나인지다.
bool CheckScores(const StateTreeBuildContext& context,
                 Span<const StateTreeEnumValueScorePair> pairs) noexcept {
    for (usize index = 0; index < pairs.Size(); ++index) {
        for (usize before = 0; before < index; ++before) {
            if (pairs[before].value == pairs[index].value) {
                Log::Error(LogStateTree,
                           "State Tree ({Asset}) node ({Node}) scores enum value {Value} twice",
                           context.TreeName(), context.NodeName(), pairs[index].value);
                return false;
            }
        }
    }

    return true;
}

} // namespace

Result<UniquePtr<StateTreeRuntimeNode>>
StateTreeCompareEnumCondition::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    if (!CheckEnum(context, instance.left.enumType, instance.right.enumType)) {
        return Result<UniquePtr<StateTreeRuntimeNode>>::Failure(ErrorCode::InvalidArgument);
    }

    return MakeStateTreeValueCondition<StateTreeCompareEnumConditionInstanceData>(
        context, [inverted = invert](const StateTreeCompareEnumConditionInstanceData& data,
                                     StateTreeExecutionContext&) noexcept {
            return (data.left == data.right) != inverted;
        });
}

Result<UniquePtr<StateTreeRuntimeNode>>
StateTreeEnumInputConsideration::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    const StateTreeEnumValueScorePairs& scores = enumValueScorePairs;
    if (!CheckEnum(context, instance.input.enumType, scores.enumType) ||
        !CheckScores(context, scores.pairs.View())) {
        return Result<UniquePtr<StateTreeRuntimeNode>>::Failure(ErrorCode::InvalidArgument);
    }

    Array<StateTreeEnumValueScorePair> pairs(context.NodeAllocator());
    if (auto copied = pairs.TryAppend(scores.pairs.View()); !copied) {
        return Result<UniquePtr<StateTreeRuntimeNode>>::Failure(copied.Error());
    }

    return MakeStateTreeValueConsideration<StateTreeEnumInputConsiderationInstanceData>(
        context, [type = scores.enumType, pairs = Move(pairs)](
                     const StateTreeEnumInputConsiderationInstanceData& data) noexcept {
            // 실행 중에 온 다른 enum의 값은 수가 같아도 같은 값이 아니다(SRD102).
            if (data.input.enumType != type) {
                return 0.0f;
            }

            for (const StateTreeEnumValueScorePair& pair : pairs) {
                if (pair.value == data.input.value) {
                    return pair.score;
                }
            }

            return 0.0f;
        });
}

StateTreeInstanceDefaults StateTreeCompareEnumCondition::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

StateTreeInstanceDefaults StateTreeEnumInputConsideration::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

} // namespace rocks
