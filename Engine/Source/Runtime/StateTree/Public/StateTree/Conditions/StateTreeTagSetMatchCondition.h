#pragma once

#include <Meta/Annotations.h>
#include <StateTree/Conditions/StateTreeTagSetMatchConditionInstanceData.h>
#include <StateTree/StateTreeCondition.h>
#include <StateTree/StateTreeInstanceDefaults.h>
#include <Tags/TagMatchType.h>

namespace rocks {

// otherTags의 태그를 tags가 하나라도(Any) 또는 모두(All) 가졌는지다(UE
// FGameplayTagContainerMatchCondition). otherTags가 비면 Any는 거짓, All은 참이다.
// 실행 문맥에 태그 사전이 있어야 한다(없으면 시작하지 못한다).
//
// 사용 예: 적 진영 가운데 하나면 공격한다: tags에 상대의 태그를 묶고 otherTags = {Team.Red,
// Team.Blue}.
ROCKS_CLASS()
class ROCKS_STATETREE_API StateTreeTagSetMatchCondition final : public StateTreeCondition {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeTagSetMatchCondition(Allocator& allocator) noexcept
        : StateTreeCondition(allocator), instance(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    // 묶지 않은 입력의 값이다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") StateTreeTagSetMatchConditionInstanceData instance;
    ROCKS_PROPERTY(Edit, Category = "Condition")
    tags::TagMatchType matchType = tags::TagMatchType::Any;
    // 참이면 하위 태그를 세지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Condition") bool exactMatch = false;
    // 참이면 결과를 뒤집는다.
    ROCKS_PROPERTY(Edit, Category = "Condition") bool invert = false;
};

} // namespace rocks
