#pragma once

#include <Abilities/Script/AbilityTargets.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <Tags/Tag.h>
#include <World/Actor.h>

namespace rocks {

// 능력을 시작시키는 이벤트의 Sparks 모양이다(UE FGameplayEventData — Docs/Design/Abilities 9.2절).
// C++는 AbilityEventData를 쓴다. 이벤트의 효과 문맥은 여기에 없다.
//
// 사용 예(Sparks — 피한 쪽이 반격한다):
//   var dodged = AbilityScriptEvent();
//   dodged.EventTag = Tag("Event.Dodged");
//   dodged.Instigator = attacker;
//   _ = World.System<AbilityWorldSystem>().SendEvent(this, dodged);
ROCKS_STRUCT(ScriptType)
struct AbilityScriptEvent {
    ROCKS_GENERATED_BODY()

    explicit AbilityScriptEvent(Allocator& allocator) noexcept
        : instigatorTags(allocator), targetTags(allocator) {
    }

    // 이벤트의 이름이다. 비울 수 없다.
    ROCKS_PROPERTY(Transient, ScriptWritable, ScriptName = "EventTag") tags::Tag tag;
    // 게임이 정하는 크기다. 예: 받은 피해.
    ROCKS_PROPERTY(Transient, ScriptWritable) float magnitude = 0.0f;
    // 일으킨 Actor와 당한 Actor다.
    ROCKS_PROPERTY(Transient, ScriptWritable) WeakObjectRef<Actor> instigator;
    ROCKS_PROPERTY(Transient, ScriptWritable) WeakObjectRef<Actor> target;
    // 게임이 정하는 객체다. 예: 맞은 무기와 방패.
    ROCKS_PROPERTY(Transient, ScriptWritable) WeakObjectRef<Object> optionalObject;
    ROCKS_PROPERTY(Transient, ScriptWritable) WeakObjectRef<Object> optionalObject2;
    // 정의의 source와 target 조건이 보는 태그다. 비었으면 두 Actor가 지금 가진 태그를 본다.
    // 이벤트가 일어난 때의 태그로 보게 하려면 넣는다. 받은 쪽에서는 보낸 쪽이 넣은 것이다.
    ROCKS_PROPERTY(Transient, ScriptWritable) tags::TagSet instigatorTags;
    ROCKS_PROPERTY(Transient, ScriptWritable) tags::TagSet targetTags;
    // 조준한 쪽이 고른 대상이다.
    ROCKS_PROPERTY(Transient, ScriptWritable) WeakObjectRef<AbilityTargets> targets;
};

} // namespace rocks
