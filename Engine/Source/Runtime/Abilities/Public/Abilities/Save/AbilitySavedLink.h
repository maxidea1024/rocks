#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 저장한 효과와 함께 떨어질 효과 하나다(Docs/Design/Abilities 5.8절).
ROCKS_STRUCT()
struct AbilitySavedLink {
    ROCKS_GENERATED_BODY()

    // AbilitySaveState::effects 안의 번호다.
    ROCKS_PROPERTY() uint32 effect = 0;
    // 건 항목의 번호다(EffectLinkTemplate::number).
    ROCKS_PROPERTY() uint32 link = 0;
    ROCKS_PROPERTY() uint32 stacksToRemove = 0;
};

} // namespace rocks
