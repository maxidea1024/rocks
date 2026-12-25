#pragma once

#include <Abilities/Save/AbilitySavedAbility.h>
#include <Abilities/Save/AbilitySavedAttribute.h>
#include <Abilities/Save/AbilitySavedEffect.h>
#include <Abilities/Save/AbilitySavedKit.h>
#include <Abilities/Save/AbilitySavedTag.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>

namespace rocks {

// 저장한 AbilitySystemComponent의 상태다(Docs/Design/Abilities 10.1절). 게임이 SaveData의 필드로
// 갖는다. 저장하지 않을 것은 배열에서 뺀다. effects와 abilities에서 빼면
// AbilitySavedEffect::linked와 AbilitySavedKit의 번호가 어긋난다. 효과는
// AbilitySaveOptions::effects로 고른다.
//
// 사용 예:
//   auto state = abilities.SaveState();
//   if (state) { save.abilities = Move(state.Value()); }
//   ...
//   auto lease = abilities.PreloadState(save.abilities);
//   // lease.Value().IsFinished()가 참이 된 뒤
//   auto report = abilities.RestoreState(save.abilities, lease.Value());
ROCKS_STRUCT()
struct AbilitySaveState {
    ROCKS_GENERATED_BODY()

    explicit AbilitySaveState(Allocator& allocator) noexcept
        : attributes(allocator), tags(allocator), effects(allocator), abilities(allocator),
          kits(allocator) {
    }

    ROCKS_PROPERTY() Array<AbilitySavedAttribute> attributes;
    ROCKS_PROPERTY() Array<AbilitySavedTag> tags;
    // 붙은 순서다.
    ROCKS_PROPERTY() Array<AbilitySavedEffect> effects;
    // 받은 순서다.
    ROCKS_PROPERTY() Array<AbilitySavedAbility> abilities;
    // 받은 순서다.
    ROCKS_PROPERTY() Array<AbilitySavedKit> kits;
};

} // namespace rocks
