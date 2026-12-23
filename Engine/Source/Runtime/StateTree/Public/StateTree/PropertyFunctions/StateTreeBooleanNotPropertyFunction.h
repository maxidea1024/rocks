#pragma once

#include <Meta/Annotations.h>
#include <StateTree/PropertyFunctions/StateTreeBooleanNotOperationPropertyFunctionInstanceData.h>
#include <StateTree/StateTreeInstanceDefaults.h>
#include <StateTree/StateTreePropertyFunction.h>

namespace rocks {

// 참과 거짓을 바꾼 값이다(UE FStateTreeBooleanNotPropertyFunction).
ROCKS_CLASS()
class ROCKS_STATETREE_API StateTreeBooleanNotPropertyFunction final
    : public StateTreePropertyFunction {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeBooleanNotPropertyFunction(Allocator& allocator) noexcept
        : StateTreePropertyFunction(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    // 묶지 않은 입력의 값이다.
    ROCKS_PROPERTY(Edit, Category = "Parameter")
    StateTreeBooleanNotOperationPropertyFunctionInstanceData instance;
};

} // namespace rocks
