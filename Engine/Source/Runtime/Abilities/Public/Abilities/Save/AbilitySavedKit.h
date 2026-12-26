#pragma once

#include <Abilities/AbilityKit.h>
#include <Abilities/Save/AbilitySavedKitEffect.h>
#include <Abilities/Save/AbilitySavedObject.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

// 저장한 받은 AbilityKit 하나다(Docs/Design/Abilities 10.1절). 준 효과와 능력은 AbilitySaveState의
// 목록에 있고, 여기는 어느 것이 이 AbilityKit의 것인지만 적는다.
ROCKS_STRUCT()
struct AbilitySavedKit {
    ROCKS_GENERATED_BODY()

    explicit AbilitySavedKit(Allocator& allocator) noexcept
        : kit(allocator), sourceObject(allocator), effects(allocator), abilities(allocator) {
    }

    ROCKS_PROPERTY() SoftObjectRef<AbilityKit> kit;
    ROCKS_PROPERTY() AbilitySavedObject sourceObject;
    // 거짓이면 저장할 때 아직 읽고 있었다. 복구할 때 처음부터 준다.
    ROCKS_PROPERTY() bool given = false;
    ROCKS_PROPERTY() Array<AbilitySavedKitEffect> effects;
    // AbilitySaveState::abilities 안의 번호다.
    ROCKS_PROPERTY() Array<uint32> abilities;
};

} // namespace rocks
