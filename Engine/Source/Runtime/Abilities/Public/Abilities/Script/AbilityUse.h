#pragma once

#include <Abilities/AbilityDefinition.h>
#include <Abilities/AbilityHandle.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

// 능력이 시작하거나 비용을 내거나 끝난 것의 Sparks 모양이다(AbilityUseWait — Docs/Design/Abilities
// 9.5절). C++는 AbilityEvent를 받는다. 듣는 때에는 능력이 이미 없을 수 있다.
ROCKS_STRUCT(ScriptType)
struct AbilityUse {
    ROCKS_GENERATED_BODY()

    explicit AbilityUse(Allocator& allocator) noexcept : definition(allocator) {
    }

    ROCKS_PROPERTY(Transient, ScriptReadOnly) AbilityHandle ability;
    // C++가 에셋 없이 준 능력이면 비었다.
    ROCKS_PROPERTY(Transient, ScriptReadOnly) SoftObjectRef<AbilityDefinition> definition;
    // 끝난 것일 때, 스스로 끝내지 않고 취소되었는지다.
    ROCKS_PROPERTY(Transient, ScriptReadOnly) bool cancelled = false;
};

} // namespace rocks
