#pragma once

#include <Meta/Annotations.h>
#include <StateTree/PropertyFunctions/StateTreeFloatCombinationPropertyFunctionInstanceData.h>
#include <StateTree/StateTreeInstanceDefaults.h>
#include <StateTree/StateTreePropertyFunction.h>

namespace rocks {

// left * right다(UE FStateTreeMultiplyFloatPropertyFunction).
ROCKS_CLASS()
class ROCKS_STATETREE_API StateTreeMultiplyFloatPropertyFunction final
    : public StateTreePropertyFunction {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeMultiplyFloatPropertyFunction(Allocator& allocator) noexcept
        : StateTreePropertyFunction(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    // 묶지 않은 입력의 값이다.
    ROCKS_PROPERTY(Edit, Category = "Parameter")
    StateTreeFloatCombinationPropertyFunctionInstanceData instance;
};

} // namespace rocks
