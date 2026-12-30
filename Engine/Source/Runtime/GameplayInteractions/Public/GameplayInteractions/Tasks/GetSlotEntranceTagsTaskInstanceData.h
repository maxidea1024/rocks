#pragma once

#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <SmartObjects/SmartObjectEntranceHandle.h>
#include <Tags/Tag.h>

namespace rocks {

// GetSlotEntranceTagsTask의 instance data다.
ROCKS_STRUCT()
struct GetSlotEntranceTagsTaskInstanceData {
    ROCKS_GENERATED_BODY()

    explicit GetSlotEntranceTagsTaskInstanceData(Allocator& allocator) noexcept
        : entranceTags(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Input", BindInput) SmartObjectEntranceHandle entrance;
    // 입구에 적힌 태그다. 자리 자신이면 비었다.
    ROCKS_PROPERTY(Edit, Category = "Output", BindOutput) tags::TagSet entranceTags;
};

} // namespace rocks
