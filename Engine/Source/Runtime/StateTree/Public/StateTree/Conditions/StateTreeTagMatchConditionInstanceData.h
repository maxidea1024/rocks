#pragma once

#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Tags/Tag.h>

namespace rocks {

// StateTreeTagMatchCondition의 입력이다(binding이 닿는다).
ROCKS_STRUCT()
struct StateTreeTagMatchConditionInstanceData {
    ROCKS_GENERATED_BODY()

    explicit StateTreeTagMatchConditionInstanceData(Allocator& allocator) noexcept
        : tags(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Parameter") tags::TagSet tags;
    ROCKS_PROPERTY(Edit, Category = "Parameter") tags::Tag tag;
};

} // namespace rocks
