#pragma once

#include <Meta/Annotations.h>
#include <StateTree/PropertyFunctions/StateTreeBreakTransformPropertyFunctionInstanceData.h>
#include <StateTree/StateTreeInstanceDefaults.h>
#include <StateTree/StateTreePropertyFunction.h>

namespace rocks {

// Transform에서 위치와 회전을 꺼낸다(UE FStateTreeBreakTransformPropertyFunction).
ROCKS_CLASS()
class ROCKS_STATETREE_API StateTreeBreakTransformPropertyFunction final
    : public StateTreePropertyFunction {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeBreakTransformPropertyFunction(Allocator& allocator) noexcept
        : StateTreePropertyFunction(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    // 묶지 않은 입력의 값이다.
    ROCKS_PROPERTY(Edit, Category = "Parameter")
    StateTreeBreakTransformPropertyFunctionInstanceData instance;
};

} // namespace rocks
