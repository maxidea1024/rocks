#include "StateTreeValuePropertyFunction.h"

#include <StateTree/PropertyFunctions/StateTreeBreakTransformPropertyFunction.h>
#include <StateTree/PropertyFunctions/StateTreeBreakTransformPropertyFunctionInstanceData.generated.h>
#include <StateTree/PropertyFunctions/StateTreeMakeTransformPropertyFunction.h>
#include <StateTree/PropertyFunctions/StateTreeMakeTransformPropertyFunctionInstanceData.generated.h>

// Transform property function이다(UE StateTreeTransformPropertyFunctions.cpp —
// Docs/Design/StateTree 11.5절).
namespace rocks {

Result<UniquePtr<StateTreeRuntimeNode>> StateTreeMakeTransformPropertyFunction::CreateRuntimeNode(
    StateTreeBuildContext& context) const noexcept {
    return MakeStateTreeValuePropertyFunction<StateTreeMakeTransformPropertyFunctionInstanceData>(
        context, [](StateTreeMakeTransformPropertyFunctionInstanceData& data) noexcept {
            data.transform = Transform{};
            data.transform.rotation = data.rotation;
            data.transform.translation = data.translation;
        });
}

Result<UniquePtr<StateTreeRuntimeNode>> StateTreeBreakTransformPropertyFunction::CreateRuntimeNode(
    StateTreeBuildContext& context) const noexcept {
    return MakeStateTreeValuePropertyFunction<StateTreeBreakTransformPropertyFunctionInstanceData>(
        context, [](StateTreeBreakTransformPropertyFunctionInstanceData& data) noexcept {
            data.translation = data.transform.translation;
            data.rotation = data.transform.rotation;
        });
}

StateTreeInstanceDefaults
StateTreeMakeTransformPropertyFunction::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

StateTreeInstanceDefaults
StateTreeBreakTransformPropertyFunction::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

} // namespace rocks
