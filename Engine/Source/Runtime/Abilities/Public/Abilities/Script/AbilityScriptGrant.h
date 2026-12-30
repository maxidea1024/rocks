#pragma once

#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <Tags/Tag.h>

namespace rocks {

// 능력을 줄 때 정하는 것의 Sparks 모양이다(UE FGameplayAbilitySpec — Docs/Design/Abilities 9.4절).
// C++는 AbilityGrantOptions를 쓴다.
//
// 사용 예(Sparks — 무기가 준 능력을 공격 버튼에 건다):
//   var grant = AbilityScriptGrant();
//   grant.SourceObject = weapon;
//   grant.InputTag = Tag("Input.Primary");
//   Fire = system.GiveAbilityWith(weapon.FireAbility, 1.0, grant);
ROCKS_STRUCT(ScriptType)
struct AbilityScriptGrant {
    ROCKS_GENERATED_BODY()

    explicit AbilityScriptGrant(Allocator& allocator) noexcept : dynamicTags(allocator) {
    }

    // 능력을 준 물건이다. 능력은 SourceObject()로 본다.
    ROCKS_PROPERTY(Transient, ScriptWritable) WeakObjectRef<Object> sourceObject;
    // 이번에 준 능력에만 더하는 태그다. 정의의 태그와 함께 본다.
    ROCKS_PROPERTY(Transient, ScriptWritable) tags::TagSet dynamicTags;
    // 능력이 듣는 입력이다. 비면 듣지 않는다.
    ROCKS_PROPERTY(Transient, ScriptWritable) tags::Tag inputTag;
    // 한 번 돌고 끝나면 뺀다.
    ROCKS_PROPERTY(Transient, ScriptWritable) bool removeAfterActivation = false;
};

} // namespace rocks
