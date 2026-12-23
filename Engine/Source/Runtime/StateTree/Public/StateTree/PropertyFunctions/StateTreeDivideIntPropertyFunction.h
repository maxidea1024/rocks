#pragma once

#include <Meta/Annotations.h>
#include <StateTree/PropertyFunctions/StateTreeIntCombinationPropertyFunctionInstanceData.h>
#include <StateTree/StateTreeInstanceDefaults.h>
#include <StateTree/StateTreePropertyFunction.h>

namespace rocks {

// left / right다(UE FStateTreeDivideIntPropertyFunction). 소수점 아래는 버린다. right가 0이면
// 0이다. INT32_MIN / -1은 INT32_MIN이다.
ROCKS_CLASS()
class ROCKS_STATETREE_API StateTreeDivideIntPropertyFunction final
    : public StateTreePropertyFunction {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeDivideIntPropertyFunction(Allocator& allocator) noexcept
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
