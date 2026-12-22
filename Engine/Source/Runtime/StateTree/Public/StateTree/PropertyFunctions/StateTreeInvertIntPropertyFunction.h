#pragma once

#include <Meta/Annotations.h>
#include <StateTree/PropertyFunctions/StateTreeSingleIntPropertyFunctionInstanceData.h>
#include <StateTree/StateTreeInstanceDefaults.h>
#include <StateTree/StateTreePropertyFunction.h>

namespace rocks {

// 부호를 바꾼 값이다(UE FStateTreeInvertIntPropertyFunction). INT32_MIN은 그대로다.
ROCKS_CLASS()
class ROCKS_STATETREE_API StateTreeInvertIntPropertyFunction final
    : public StateTreePropertyFunction {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeInvertIntPropertyFunction(Allocator& allocator) noexcept
        : StateTreePropertyFunction(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    // 묶지 않은 입력의 값이다.
    ROCKS_PROPERTY(Edit, Category = "Parameter")
    StateTreeSingleIntPropertyFunctionInstanceData instance;
};

} // namespace rocks
