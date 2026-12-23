#pragma once

#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Tags/Tag.h>

namespace rocks {

// StateTreeTagSetMatchCondition의 입력이다(binding이 닿는다).
ROCKS_STRUCT()
struct StateTreeTagSetMatchConditionInstanceData {
    ROCKS_GENERATED_BODY()

    explicit StateTreeTagSetMatchConditionInstanceData(Allocator& allocator) noexcept
        : tags(allocator), otherTags(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Input", BindInput) tags::TagSet tags;
    ROCKS_PROPERTY(Edit, Category = "Parameter") tags::TagSet otherTags;
};

} // namespace rocks
