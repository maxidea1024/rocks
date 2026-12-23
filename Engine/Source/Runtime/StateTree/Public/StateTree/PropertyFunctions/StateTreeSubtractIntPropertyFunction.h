#pragma once

#include <Meta/Annotations.h>
#include <StateTree/PropertyFunctions/StateTreeIntCombinationPropertyFunctionInstanceData.h>
#include <StateTree/StateTreeInstanceDefaults.h>
#include <StateTree/StateTreePropertyFunction.h>

namespace rocks {

// left - right다(UE FStateTreeSubtractIntPropertyFunction). int32 범위를 넘으면 2의 보수로 돈다.
ROCKS_CLASS()
class ROCKS_STATETREE_API StateTreeSubtractIntPropertyFunction final
    : public StateTreePropertyFunction {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeSubtractIntPropertyFunction(Allocator& allocator) noexcept
        : StateTreePropertyFunction(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    // 묶지 않은 입력의 값이다.
    ROCKS_PROPERTY(Edit, Category = "Parameter")
    StateTreeIntCombinationPropertyFunctionInstanceData instance;
};

} // namespace rocks
