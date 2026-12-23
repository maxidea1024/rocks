#pragma once

#include <Meta/Annotations.h>
#include <StateTree/Considerations/StateTreeEnumInputConsiderationInstanceData.h>
#include <StateTree/Considerations/StateTreeEnumValueScorePairs.h>
#include <StateTree/StateTreeConsideration.h>
#include <StateTree/StateTreeInstanceDefaults.h>

namespace rocks {

// input과 같은 값의 점수를 준다(UE FStateTreeEnumInputConsideration). 목록에 없으면 0이다. 실행 때
// input의 enum이 목록의 것과 다르면 0이다(Docs/Design/StateTree 11.12절 SRD102).
//
// 사용 예: 날씨에 따라 실내 활동의 점수를 정한다: 비 1.0, 흐림 0.5(맑음은 적지 않아 0).
ROCKS_CLASS()
class ROCKS_STATETREE_API StateTreeEnumInputConsideration final : public StateTreeConsideration {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeEnumInputConsideration(Allocator& allocator) noexcept
        : StateTreeConsideration(allocator), enumValueScorePairs(allocator) {
    }

    Result<UniquePtr<StateTreeRuntimeNode>>
    CreateRuntimeNode(StateTreeBuildContext& context) const noexcept override;

    StateTreeInstanceDefaults InstanceDefaults() const noexcept override;

    // 묶지 않은 입력의 값이다.
    ROCKS_PROPERTY(Edit, Category = "Parameter")
    StateTreeEnumInputConsiderationInstanceData instance;
    ROCKS_PROPERTY(Edit, Category = "Score") StateTreeEnumValueScorePairs enumValueScorePairs;
};

} // namespace rocks
