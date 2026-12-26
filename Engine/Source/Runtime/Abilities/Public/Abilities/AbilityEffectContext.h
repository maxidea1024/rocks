#pragma once

#include <Abilities/AbilityHandle.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/InstancedStruct.h>
#include <Object/ObjectHandle.h>
#include <World/Physics/HitResult.h>

namespace rocks {

// 효과를 누가 무엇으로 썼는지다(UE FGameplayEffectContext — Docs/Design/Abilities 3.5절). 객체는
// 약하게 가리킨다. 살아 있는지는 쓰는 쪽이 본다.
//
// 사용 예(화살이 맞은 자리를 함께 넘긴다):
//   AbilityEffectContext context = archer.MakeEffectContext();
//   context.causer = arrow;
//   context.hit = hit;
struct ROCKS_ABILITIES_API AbilityEffectContext {
    // custom이 있으면 그 값도 베낀다. 오류: 베낄 수 없는 구조체면 Unsupported, 할당 실패.
    Result<AbilityEffectContext> TryClone(Allocator& allocator) const noexcept;

    // 능력을 가진 Actor다.
    ObjectHandle instigator{};
    // 효과를 옮긴 Actor다. 화살이나 폭탄이고, 없으면 몸 Actor다.
    ObjectHandle causer{};
    // 효과를 쓴 AbilitySystemComponent다.
    ObjectHandle sourceComponent{};
    // 게임이 정하는 객체다. 예: 효과를 준 무기.
    ObjectHandle sourceObject{};
    // 맞은 자리다.
    Optional<HitResult> hit{};
    // 효과가 시작된 곳이다(cm). 폭발의 가운데처럼 맞은 자리와 다를 때 쓴다.
    Optional<Vec3d> origin{};
    // 능력이 만든 효과면 그 능력과 에셋, 그때의 레벨이다(6.5절). 능력을 뺀 뒤에도 남는다. 아니면
    // 비었다.
    AbilityHandle ability{};
    AssetId abilityDefinition{};
    float abilityLevel = 0.0f;
    // 게임이 더하는 값이다.
    InstancedStruct<> custom{};
};

} // namespace rocks
