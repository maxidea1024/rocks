#pragma once

#include <Meta/Annotations.h>
#include <StateTree/Conditions/StateTreeTagQueryConditionInstanceData.h>
#include <StateTree/StateTreeCondition.h>
#include <StateTree/StateTreeInstanceDefaults.h>
#include <Tags/TagQuery.h>

namespace rocks {

// tags가 질의에 맞는지다(UE FGameplayTagQueryCondition). 빈 질의는 거짓이다. 모양이 깨진 질의는
// 컴파일 Error다.
// 실행 문맥에 태그 사전이 있어야 한다(없으면 시작하지 못한다).
//
// 사용 예: 붉은 팀이고 기절하지 않은 상대만 노린다. 질의는 tags::TagQueryBuilder로 만든다.
ROCKS_CLASS()
class ROCKS_STATETREE_API StateTreeTagQueryCondition final : public StateTreeCondition {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeTagQueryCondition(Allocator& allocator) noexcept
        : StateTreeCondition(allocator), instance(allocator), query(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    // 묶지 않은 입력의 값이다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") StateTreeTagQueryConditionInstanceData instance;
    ROCKS_PROPERTY(Edit, Category = "Condition") tags::TagQuery query;
    // 참이면 결과를 뒤집는다.
    ROCKS_PROPERTY(Edit, Category = "Condition") bool invert = false;
};

} // namespace rocks
