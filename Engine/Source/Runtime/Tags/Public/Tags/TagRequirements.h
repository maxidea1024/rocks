#pragma once

#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Tags/Tag.h>
#include <Tags/TagQuery.h>

namespace rocks::tags {

// 저장하는 태그 조건이다(UE FGameplayTagRequirements — Docs/Design/TagDictionary.ko.md 8.1절). 셋을
// 모두 지켜야 맞고, 비면 늘 맞는다. 실행할 때는 ResolvedTagRequirements로 바꿔 견준다.
//
// 사용 예:
//   ROCKS_PROPERTY(Edit, Category = "Rule") tags::TagRequirements targetTags;
ROCKS_STRUCT()
struct TagRequirements {
    ROCKS_GENERATED_BODY()

    explicit TagRequirements(Allocator& allocator) noexcept
        : required(allocator), ignored(allocator), query(allocator) {
    }

    bool IsEmpty() const noexcept {
        return required.tags.IsEmpty() && ignored.tags.IsEmpty() && query.IsEmpty();
    }

    // 모두 있어야 하는 태그다. 하위 태그가 있어도 있는 것이다.
    ROCKS_PROPERTY(Edit, Category = "Tags") TagSet required;
    // 하나라도 있으면 맞지 않는 태그다.
    ROCKS_PROPERTY(Edit, Category = "Tags") TagSet ignored;
    // 더 복잡한 조건이다. 비면 보지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Tags") TagQuery query;
};

} // namespace rocks::tags
