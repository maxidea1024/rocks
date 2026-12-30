#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>
#include <Tags/Tag.h>

namespace rocks {

// 코드가 건 태그 하나다(Docs/Design/Abilities 10.1절).
ROCKS_STRUCT()
struct AbilitySavedTag {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() tags::Tag tag;
    // 건 수다.
    ROCKS_PROPERTY() uint32 count = 0;
};

} // namespace rocks
