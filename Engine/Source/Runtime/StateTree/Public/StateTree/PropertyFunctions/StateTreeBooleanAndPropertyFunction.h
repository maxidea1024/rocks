#pragma once

#include <Meta/Annotations.h>
#include <StateTree/PropertyFunctions/StateTreeBooleanOperationPropertyFunctionInstanceData.h>
#include <StateTree/StateTreeInstanceDefaults.h>
#include <StateTree/StateTreePropertyFunction.h>

namespace rocks {

// 둘 다 참인지다(UE FStateTreeBooleanAndPropertyFunction).
ROCKS_CLASS()
class ROCKS_STATETREE_API StateTreeBooleanAndPropertyFunction final
    : public StateTreePropertyFunction {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeBooleanAndPropertyFunction(Allocator& allocator) noexcept
        : StateTreePropertyFunction(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    // 묶지 않은 입력의 값이다.
    ROCKS_PROPERTY(Edit, Category = "Parameter")
    StateTreeBooleanOperationPropertyFunctionInstanceData instance;
};

} // namespace rocks
