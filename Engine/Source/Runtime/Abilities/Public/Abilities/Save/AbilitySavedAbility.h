#pragma once

#include <Abilities/AbilityDefinition.h>
#include <Abilities/Save/AbilitySavedCallerValue.h>
#include <Abilities/Save/AbilitySavedObject.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <Tags/Tag.h>

namespace rocks {

// 저장한 받은 능력 하나다(Docs/Design/Abilities 10.1절).
ROCKS_STRUCT()
struct AbilitySavedAbility {
    ROCKS_GENERATED_BODY()

    explicit AbilitySavedAbility(Allocator& allocator) noexcept
        : definition(allocator), dynamicTags(allocator), sourceObject(allocator),
          callerValues(allocator) {
    }

    ROCKS_PROPERTY() SoftObjectRef<AbilityDefinition> definition;
    ROCKS_PROPERTY() float level = 1.0f;
    ROCKS_PROPERTY() tags::Tag inputTag;
    // 줄 때 더한 태그다.
    ROCKS_PROPERTY() tags::TagSet dynamicTags;
    ROCKS_PROPERTY() AbilitySavedObject sourceObject;
    ROCKS_PROPERTY() bool removeAfterActivation = false;
    // 떨어진 효과가 남긴 능력이면 그 효과에 넣었던 크기다.
    ROCKS_PROPERTY() Array<AbilitySavedCallerValue> callerValues;
};

} // namespace rocks
