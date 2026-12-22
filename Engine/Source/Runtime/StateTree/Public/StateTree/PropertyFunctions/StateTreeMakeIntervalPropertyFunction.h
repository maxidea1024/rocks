#pragma once

#include <Meta/Annotations.h>
#include <StateTree/PropertyFunctions/StateTreeMakeIntervalPropertyFunctionInstanceData.h>
#include <StateTree/StateTreeInstanceDefaults.h>
#include <StateTree/StateTreePropertyFunction.h>

namespace rocks {

// 두 끝으로 구간을 만든다(UE FStateTreeMakeIntervalPropertyFunction). 순서를 바꾸거나 검사하지
// 않는다.
ROCKS_CLASS()
class ROCKS_STATETREE_API StateTreeMakeIntervalPropertyFunction final
    : public StateTreePropertyFunction {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeMakeIntervalPropertyFunction(Allocator& allocator) noexcept
        : StateTreePropertyFunction(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    // 묶지 않은 입력의 값이다.
    ROCKS_PROPERTY(Edit, Category = "Parameter")
    StateTreeMakeIntervalPropertyFunctionInstanceData instance;
};

} // namespace rocks
