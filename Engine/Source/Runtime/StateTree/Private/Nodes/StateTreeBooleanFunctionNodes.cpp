#include "StateTreeValuePropertyFunction.h"

#include <StateTree/PropertyFunctions/StateTreeBooleanAndPropertyFunction.h>
#include <StateTree/PropertyFunctions/StateTreeBooleanNotOperationPropertyFunctionInstanceData.generated.h>
#include <StateTree/PropertyFunctions/StateTreeBooleanNotPropertyFunction.h>
#include <StateTree/PropertyFunctions/StateTreeBooleanOperationPropertyFunctionInstanceData.generated.h>
#include <StateTree/PropertyFunctions/StateTreeBooleanOrPropertyFunction.h>
#include <StateTree/PropertyFunctions/StateTreeBooleanXOrPropertyFunction.h>

// 논리 property function이다(UE StateTreeBooleanAlgebraPropertyFunctions.cpp —
// Docs/Design/StateTree 11.5절).
namespace rocks {

Result<UniquePtr<StateTreeRuntimeNode>> StateTreeBooleanAndPropertyFunction::CreateRuntimeNode(
    StateTreeBuildContext& context) const noexcept {
    return MakeStateTreeValuePropertyFunction<
        StateTreeBooleanOperationPropertyFunctionInstanceData>(
        context, [](StateTreeBooleanOperationPropertyFunctionInstanceData& data) noexcept {
            data.result = data.left && data.right;
        });
}

Result<UniquePtr<StateTreeRuntimeNode>> StateTreeBooleanOrPropertyFunction::CreateRuntimeNode(
    StateTreeBuildContext& context) const noexcept {
    return MakeStateTreeValuePropertyFunction<
        StateTreeBooleanOperationPropertyFunctionInstanceData>(
        context, [](StateTreeBooleanOperationPropertyFunctionInstanceData& data) noexcept {
            data.result = data.left || data.right;
        });
}

Result<UniquePtr<StateTreeRuntimeNode>> StateTreeBooleanXOrPropertyFunction::CreateRuntimeNode(
    StateTreeBuildContext& context) const noexcept {
    return MakeStateTreeValuePropertyFunction<
        StateTreeBooleanOperationPropertyFunctionInstanceData>(
        context, [](StateTreeBooleanOperationPropertyFunctionInstanceData& data) noexcept {
            data.result = data.left != data.right;
        });
}

Result<UniquePtr<StateTreeRuntimeNode>> StateTreeBooleanNotPropertyFunction::CreateRuntimeNode(
    StateTreeBuildContext& context) const noexcept {
    return MakeStateTreeValuePropertyFunction<
        StateTreeBooleanNotOperationPropertyFunctionInstanceData>(
        context, [](StateTreeBooleanNotOperationPropertyFunctionInstanceData& data) noexcept {
            data.result = !data.input;
        });
}

StateTreeInstanceDefaults StateTreeBooleanAndPropertyFunction::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

StateTreeInstanceDefaults StateTreeBooleanOrPropertyFunction::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

StateTreeInstanceDefaults StateTreeBooleanXOrPropertyFunction::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

StateTreeInstanceDefaults StateTreeBooleanNotPropertyFunction::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

} // namespace rocks
