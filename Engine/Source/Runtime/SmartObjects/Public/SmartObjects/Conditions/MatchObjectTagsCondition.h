#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Tags/TagQuery.h>
#include <WorldConditions/WorldCondition.h>

namespace rocks {

// 객체의 실행 태그가 query에 맞는지 본다(UE FSmartObjectWorldConditionObjectTagQuery —
// Docs/Design/SmartObject 4.10절). SmartObjectSubsystem::AddTag·RemoveTag로 바뀐 태그를 본다.
//
// 사용 예: 부서진 기계는 고칠 때까지 고르지 않는다. 정의의 객체 조건에 이것을 두고 query를
// "State.Broken이 없다"로 둔다. 게임은 부서질 때 AddTag, 고치면 RemoveTag를 부른다.
ROCKS_CLASS(DisplayName = "Match Object Tags", Category = "Smart Object")
class ROCKS_SMARTOBJECTS_API MatchObjectTagsCondition final : public WorldCondition {
    ROCKS_GENERATED_BODY()

public:
    explicit MatchObjectTagsCondition(Allocator& allocator) noexcept
        : WorldCondition(allocator), query(allocator) {
    }

    Result<UniquePtr<WorldRuntimeCondition>>
    CreateRuntimeCondition(WorldConditionBuildContext& context) const noexcept override;

    // 비면 아무 태그에도 맞지 않으므로 만들기가 거부한다.
    ROCKS_PROPERTY(Edit, Category = "Condition",
                   Help = "Run-time tags of the smart object must match this query.")
    tags::TagQuery query;
};

} // namespace rocks
