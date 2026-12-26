#pragma once

#include <Abilities/AbilityEffect.h>
#include <Abilities/AttributeRef.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <Object/SoftObjectRef.h>
#include <Tags/Tag.h>
#include <World/Actor.h>

namespace rocks {

// 효과를 고르는 조건의 Sparks 모양이다(UE FGameplayEffectQuery — Docs/Design/Abilities 9.4절). 채운
// 칸을 모두 만족하는 효과를 고른다. 모두 비면 아무것도 고르지 않는다. 태그 칸은 하나라도 가졌으면
// 맞는다. 더 복잡한 태그 조건은 C++의 AbilityEffectQuery만 받는다.
//
// 사용 예(Sparks — 이 마법사가 건 둔화를 지운다):
//   var slowed = AbilityScriptEffectQuery();
//   slowed.EffectAsset = Slow;
//   slowed.Instigator = wizard;
//   _ = system.RemoveEffects(slowed);
ROCKS_STRUCT(ScriptType)
struct AbilityScriptEffectQuery {
    ROCKS_GENERATED_BODY()

    explicit AbilityScriptEffectQuery(Allocator& allocator) noexcept
        : effectAsset(allocator), owningTags(allocator), assetTags(allocator),
          sourceTags(allocator) {
    }

    ROCKS_PROPERTY(Transient, ScriptWritable) SoftObjectRef<AbilityEffect> effectAsset;
    // 이 수치를 바꾸는 효과다.
    ROCKS_PROPERTY(Transient, ScriptWritable) AttributeRef attribute;
    // 효과 자신의 태그와 대상에 주는 태그를 함께 본다.
    ROCKS_PROPERTY(Transient, ScriptWritable) tags::TagSet owningTags;
    // 효과 자신의 태그만 본다.
    ROCKS_PROPERTY(Transient, ScriptWritable) tags::TagSet assetTags;
    // 적용할 때 원본이 가졌던 태그다.
    ROCKS_PROPERTY(Transient, ScriptWritable) tags::TagSet sourceTags;
    ROCKS_PROPERTY(Transient, ScriptWritable) WeakObjectRef<Actor> instigator;
    ROCKS_PROPERTY(Transient, ScriptWritable) WeakObjectRef<Object> sourceObject;
    // 조건이 없는 효과도 고른다. 다른 칸을 채우면 그것도 만족해야 한다.
    ROCKS_PROPERTY(Transient, ScriptWritable) bool matchAll = false;
};

} // namespace rocks
