#pragma once

#include <Meta/Annotations.h>
#include <StateTree/PropertyFunctions/StateTreeBooleanOperationPropertyFunctionInstanceData.h>
#include <StateTree/StateTreeInstanceDefaults.h>
#include <StateTree/StateTreePropertyFunction.h>

namespace rocks {

// 하나라도 참인지다(UE FStateTreeBooleanOrPropertyFunction).
ROCKS_CLASS()
class ROCKS_STATETREE_API StateTreeBooleanOrPropertyFunction final
    : public StateTreePropertyFunction {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeBooleanOrPropertyFunction(Allocator& allocator) noexcept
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
