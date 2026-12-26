#pragma once

#include <Abilities/AbilityEffect.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

// AbilitySystemComponent가 시작할 때 자기에게 거는 효과 하나다(UE 게임이 저마다 만드는 처음 효과
// 목록 — Docs/Design/Abilities 6.3절). 예: 처음 체력과 마나를 정하는 즉시 효과, 마나 회복.
ROCKS_STRUCT()
struct StartingEffect {
    ROCKS_GENERATED_BODY()

    explicit StartingEffect(Allocator& allocator) noexcept : effect(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Effect") SoftObjectRef<AbilityEffect> effect;
    ROCKS_PROPERTY(Edit, Category = "Effect") float level = 1.0f;
};

} // namespace rocks
