#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Tags/TagQuery.h>
#include <WorldConditions/WorldCondition.h>

namespace rocks {

// 자리의 실행 태그가 query에 맞는지 본다(UE FSmartObjectWorldConditionSlotTagQuery —
// Docs/Design/SmartObject 4.10절). SmartObjectSubsystem::AddSlotTag·RemoveSlotTag로 바뀐 태그를
// 본다. 자리의 선택 조건에만 쓴다. 객체 전체의 조건에는 자리가 없어 거짓이다.
ROCKS_CLASS(DisplayName = "Match Slot Tags", Category = "Smart Object")
class ROCKS_SMARTOBJECTS_API MatchSlotTagsCondition final : public WorldCondition {
    ROCKS_GENERATED_BODY()

public:
    explicit MatchSlotTagsCondition(Allocator& allocator) noexcept
        : WorldCondition(allocator), query(allocator) {
    }

    Result<UniquePtr<WorldRuntimeCondition>>
    CreateRuntimeCondition(WorldConditionBuildContext& context) const noexcept override;

    // 비면 아무 태그에도 맞지 않으므로 만들기가 거부한다.
    ROCKS_PROPERTY(Edit, Category = "Condition",
                   Help = "Run-time tags of the slot must match this query.")
    tags::TagQuery query;
};

} // namespace rocks
