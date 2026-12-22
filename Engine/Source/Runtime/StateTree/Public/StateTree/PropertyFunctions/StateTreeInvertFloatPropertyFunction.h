#pragma once

#include <Meta/Annotations.h>
#include <StateTree/PropertyFunctions/StateTreeSingleFloatPropertyFunctionInstanceData.h>
#include <StateTree/StateTreeInstanceDefaults.h>
#include <StateTree/StateTreePropertyFunction.h>

namespace rocks {

// 부호를 바꾼 값이다(역수가 아니다)(UE FStateTreeInvertFloatPropertyFunction).
ROCKS_CLASS()
class ROCKS_STATETREE_API StateTreeInvertFloatPropertyFunction final
    : public StateTreePropertyFunction {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeInvertFloatPropertyFunction(Allocator& allocator) noexcept
        : StateTreePropertyFunction(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    // 묶지 않은 입력의 값이다.
    ROCKS_PROPERTY(Edit, Category = "Parameter")
    StateTreeSingleFloatPropertyFunctionInstanceData instance;
};

} // namespace rocks
