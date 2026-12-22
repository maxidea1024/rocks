#pragma once

#include <GameplayStateTree/PropertyFunctions/StateTreeGetActorLocationPropertyFunctionInstanceData.h>
#include <Meta/Annotations.h>
#include <StateTree/StateTreeInstanceDefaults.h>
#include <StateTree/StateTreePropertyFunction.h>

namespace rocks {

// Actor의 위치다(UE FStateTreeGetActorLocationPropertyFunction). Actor가 없으면 0이다.
//
// 사용 예: 거리 condition의 한쪽 끝에 문맥 `Actor`의 위치를 묶는다.
ROCKS_CLASS()
class ROCKS_GAMEPLAYSTATETREE_API StateTreeGetActorLocationPropertyFunction final
    : public StateTreePropertyFunction {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeGetActorLocationPropertyFunction(Allocator& allocator) noexcept
        : StateTreePropertyFunction(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Parameter")
    StateTreeGetActorLocationPropertyFunctionInstanceData instance;
};

} // namespace rocks
