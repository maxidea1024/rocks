#pragma once

#include <Meta/Annotations.h>
#include <StateTree/PropertyFunctions/StateTreeMakeTransformPropertyFunctionInstanceData.h>
#include <StateTree/StateTreeInstanceDefaults.h>
#include <StateTree/StateTreePropertyFunction.h>

namespace rocks {

// 위치와 회전으로 Transform을 만든다(UE FStateTreeMakeTransformPropertyFunction). scale은 1이다.
ROCKS_CLASS()
class ROCKS_STATETREE_API StateTreeMakeTransformPropertyFunction final
    : public StateTreePropertyFunction {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeMakeTransformPropertyFunction(Allocator& allocator) noexcept
        : StateTreePropertyFunction(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    // 묶지 않은 입력의 값이다.
    ROCKS_PROPERTY(Edit, Category = "Parameter")
    StateTreeMakeTransformPropertyFunctionInstanceData instance;
};

} // namespace rocks
