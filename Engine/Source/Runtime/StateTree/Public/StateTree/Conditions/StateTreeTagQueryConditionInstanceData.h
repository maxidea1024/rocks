#pragma once

#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Tags/Tag.h>

namespace rocks {

// StateTreeTagQueryCondition의 입력이다(binding이 닿는다).
ROCKS_STRUCT()
struct StateTreeTagQueryConditionInstanceData {
    ROCKS_GENERATED_BODY()

    explicit StateTreeTagQueryConditionInstanceData(Allocator& allocator) noexcept
        : tags(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Input", BindInput) tags::TagSet tags;
};

} // namespace rocks
