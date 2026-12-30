#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Tags/Tag.h>

namespace rocks {

// 쓰는 쪽이 적용 값에 넣은 크기 하나다(Docs/Design/Abilities 10.1절).
ROCKS_STRUCT()
struct AbilitySavedCallerValue {
    ROCKS_GENERATED_BODY()

    explicit AbilitySavedCallerValue(Allocator& allocator) noexcept : name(allocator) {
    }

    // 비었으면 name으로 넣은 것이다.
    ROCKS_PROPERTY() tags::Tag tag;
    ROCKS_PROPERTY() String name;
    ROCKS_PROPERTY() float value = 0.0f;
};

} // namespace rocks
