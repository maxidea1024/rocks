#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 저장한 AbilityKit이 건 효과 하나다(Docs/Design/Abilities 10.1절).
ROCKS_STRUCT()
struct AbilitySavedKitEffect {
    ROCKS_GENERATED_BODY()

    // AbilitySaveState::effects 안의 번호다.
    ROCKS_PROPERTY() uint32 effect = 0;
    // AbilityKit이 늘린 쌓인 수다. 뺄 때 이만큼 준다.
    ROCKS_PROPERTY() uint32 stacks = 0;
};

} // namespace rocks
