#pragma once

#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <SmartObjects/SmartObjectSlotHandle.h>
#include <Tags/Tag.h>

namespace rocks {

// SlotTagsMatchCondition의 instance data다.
ROCKS_STRUCT()
struct SlotTagsMatchConditionInstanceData {
    ROCKS_GENERATED_BODY()

    explicit SlotTagsMatchConditionInstanceData(Allocator& allocator) noexcept
        : tagsToMatch(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Input", BindInput) SmartObjectSlotHandle slot;
    ROCKS_PROPERTY(Edit, Category = "Parameter") tags::TagSet tagsToMatch;
};

} // namespace rocks
