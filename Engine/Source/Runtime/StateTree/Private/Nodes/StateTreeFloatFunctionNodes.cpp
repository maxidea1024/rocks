#include "StateTreeValuePropertyFunction.h"

#include <Core/Math/MathUtility.h>
#include <StateTree/PropertyFunctions/StateTreeAbsoluteFloatPropertyFunction.h>
#include <StateTree/PropertyFunctions/StateTreeAddFloatPropertyFunction.h>
#include <StateTree/PropertyFunctions/StateTreeDivideFloatPropertyFunction.h>
#include <StateTree/PropertyFunctions/StateTreeFloatCombinationPropertyFunctionInstanceData.generated.h>
#include <StateTree/PropertyFunctions/StateTreeInvertFloatPropertyFunction.h>
#include <StateTree/PropertyFunctions/StateTreeMakeIntervalPropertyFunction.h>
#include <StateTree/PropertyFunctions/StateTreeMakeIntervalPropertyFunctionInstanceData.generated.h>
#include <StateTree/PropertyFunctions/StateTreeMultiplyFloatPropertyFunction.h>
#include <StateTree/PropertyFunctions/StateTreeSingleFloatPropertyFunctionInstanceData.generated.h>
#include <StateTree/PropertyFunctions/StateTreeSubtractFloatPropertyFunction.h>

// 실수·구간 property function이다(UE StateTreeFloatPropertyFunctions.cpp·
// StateTreeIntervalPropertyFunctions.cpp — Docs/Design/StateTree 11.5절).
namespace rocks {

Result<UniquePtr<StateTreeRuntimeNode>> StateTreeAddFloatPropertyFunction::CreateRuntimeNode(
    StateTreeBuildContext& context) const noexcept {
    return MakeStateTreeValuePropertyFunction<
        StateTreeFloatCombinationPropertyFunctionInstanceData>(
        context, [](StateTreeFloatCombinationPropertyFunctionInstanceData& data) noexcept {
            data.result = data.left + data.right;
        });
}

Result<UniquePtr<StateTreeRuntimeNode>> StateTreeSubtractFloatPropertyFunction::CreateRuntimeNode(
    StateTreeBuildContext& context) const noexcept {
    return MakeStateTreeValuePropertyFunction<
        StateTreeFloatCombinationPropertyFunctionInstanceData>(
        context, [](StateTreeFloatCombinationPropertyFunctionInstanceData& data) noexcept {
            data.result = data.left - data.right;
        });
}

Result<UniquePtr<StateTreeRuntimeNode>> StateTreeMultiplyFloatPropertyFunction::CreateRuntimeNode(
    StateTreeBuildContext& context) const noexcept {
    return MakeStateTreeValuePropertyFunction<
        StateTreeFloatCombinationPropertyFunctionInstanceData>(
        context, [](StateTreeFloatCombinationPropertyFunctionInstanceData& data) noexcept {
            data.result = data.left * data.right;
        });
}

Result<UniquePtr<StateTreeRuntimeNode>> StateTreeDivideFloatPropertyFunction::CreateRuntimeNode(
    StateTreeBuildContext& context) const noexcept {
    return MakeStateTreeValuePropertyFunction<
        StateTreeFloatCombinationPropertyFunctionInstanceData>(
        context, [](StateTreeFloatCombinationPropertyFunctionInstanceData& data) noexcept {
            data.result = data.right != 0.0f ? data.left / data.right : 0.0f;
        });
}

Result<UniquePtr<StateTreeRuntimeNode>> StateTreeInvertFloatPropertyFunction::CreateRuntimeNode(
    StateTreeBuildContext& context) const noexcept {
    return MakeStateTreeValuePropertyFunction<StateTreeSingleFloatPropertyFunctionInstanceData>(
        context, [](StateTreeSingleFloatPropertyFunctionInstanceData& data) noexcept {
            data.result = -data.input;
        });
}

Result<UniquePtr<StateTreeRuntimeNode>> StateTreeAbsoluteFloatPropertyFunction::CreateRuntimeNode(
    StateTreeBuildContext& context) const noexcept {
    return MakeStateTreeValuePropertyFunction<StateTreeSingleFloatPropertyFunctionInstanceData>(
        context, [](StateTreeSingleFloatPropertyFunctionInstanceData& data) noexcept {
            data.result = math::Abs(data.input);
        });
}

Result<UniquePtr<StateTreeRuntimeNode>> StateTreeMakeIntervalPropertyFunction::CreateRuntimeNode(
    StateTreeBuildContext& context) const noexcept {
    return MakeStateTreeValuePropertyFunction<StateTreeMakeIntervalPropertyFunctionInstanceData>(
        context, [](StateTreeMakeIntervalPropertyFunctionInstanceData& data) noexcept {
            data.result = Interval<float>(data.min, data.max);
        });
}

StateTreeInstanceDefaults StateTreeAddFloatPropertyFunction::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

StateTreeInstanceDefaults
StateTreeSubtractFloatPropertyFunction::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

StateTreeInstanceDefaults
StateTreeMultiplyFloatPropertyFunction::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

StateTreeInstanceDefaults StateTreeDivideFloatPropertyFunction::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

StateTreeInstanceDefaults StateTreeInvertFloatPropertyFunction::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

StateTreeInstanceDefaults
StateTreeAbsoluteFloatPropertyFunction::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

StateTreeInstanceDefaults StateTreeMakeIntervalPropertyFunction::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

} // namespace rocks
