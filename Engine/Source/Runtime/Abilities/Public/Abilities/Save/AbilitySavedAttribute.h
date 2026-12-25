#pragma once

#include <Base/Guid.h>
#include <Meta/Annotations.h>

namespace rocks {

// 저장한 수치 하나다(Docs/Design/Abilities 10.1절).
ROCKS_STRUCT()
struct AbilitySavedAttribute {
    ROCKS_GENERATED_BODY()

    // AttributeKey::field다. 필드의 이름을 바꿔도 같다.
    ROCKS_PROPERTY() Guid attribute;
    ROCKS_PROPERTY() float baseValue = 0.0f;
};

} // namespace rocks
