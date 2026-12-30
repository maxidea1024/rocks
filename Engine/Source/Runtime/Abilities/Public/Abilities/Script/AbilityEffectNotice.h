#pragma once

#include <Abilities/AbilityEffect.h>
#include <Abilities/AbilityEffectEventKind.h>
#include <Abilities/AbilityEffectHandle.h>
#include <Abilities/AbilityEffectRemoval.h>
#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <Object/SoftObjectRef.h>
#include <World/Actor.h>

namespace rocks {

class AbilitySystemComponent;

// 효과에 일어난 일의 Sparks 모양이다(Docs/Design/Abilities 9.4절). C++는 AbilityEffectEvent를
// 받는다. Sparks는 다음 스크립트 단계에 듣기도 하므로 그때는 효과가 없을 수 있다.
ROCKS_STRUCT(ScriptType)
struct AbilityEffectNotice {
    ROCKS_GENERATED_BODY()

    explicit AbilityEffectNotice(Allocator& allocator) noexcept : effectAsset(allocator) {
    }

    ROCKS_PROPERTY(Transient, ScriptReadOnly)
    AbilityEffectEventKind kind = AbilityEffectEventKind::Applied;
    // 즉시 효과면 비었다. Blocked면 막은 효과다.
    ROCKS_PROPERTY(Transient, ScriptReadOnly) AbilityEffectHandle effect;
    // C++가 에셋 없이 만든 효과면 비었다.
    ROCKS_PROPERTY(Transient, ScriptReadOnly) SoftObjectRef<AbilityEffect> effectAsset;
    // 효과가 적용된 컴포넌트다.
    ROCKS_PROPERTY(Transient, ScriptReadOnly) WeakObjectRef<AbilitySystemComponent> target;
    ROCKS_PROPERTY(Transient, ScriptReadOnly) WeakObjectRef<Actor> instigator;
    ROCKS_PROPERTY(Transient, ScriptReadOnly) WeakObjectRef<Actor> causer;
    ROCKS_PROPERTY(Transient, ScriptReadOnly) float level = 0.0f;
    // StacksChanged면 앞에 알린 수다. 아니면 stacks와 같다.
    ROCKS_PROPERTY(Transient, ScriptReadOnly) uint32 oldStacks = 0;
    ROCKS_PROPERTY(Transient, ScriptReadOnly) uint32 stacks = 0;
    ROCKS_PROPERTY(Transient, ScriptReadOnly) bool inhibited = false;
    // Removed일 때만 정해진다.
    ROCKS_PROPERTY(Transient, ScriptReadOnly)
    AbilityEffectRemoval removal = AbilityEffectRemoval::None;
};

} // namespace rocks
