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
// 갖는다. 저장하지 않을 수치와 태그는 배열에서 뺀다. 능력은 AbilitySavedKit이 번호로 가리키므로
// RemoveAbility로 뺀다. 효과는 AbilitySaveOptions::effects로 고른다.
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

    // index번째 능력을 뺀다. 그 능력을 준 AbilityKit에서도 빠진다. 없는 번호면 아무것도 하지
    // 않는다.
    void RemoveAbility(uint32 index) noexcept {
        if (!abilities.TryRemoveAt(index)) {
            return;
        }

        for (AbilitySavedKit& kit : kits) {
            for (usize left = kit.abilities.Size(); left != 0; --left) {
                uint32& ability = kit.abilities[left - 1];
                if (ability == index) {
                    (void)kit.abilities.TryRemoveAt(left - 1);
                } else if (ability > index) {
                    --ability;
                }
            }
        }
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
