#pragma once

#include <Abilities/AbilityInstancing.h>
#include <AssetRuntime/Package.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/ClassRef.h>
#include <Object/PropertyBag.h>
#include <Tags/Tag.h>
#include <Tags/TagRequirements.h>

namespace rocks {

class Ability;

// 능력의 데이터다(UE UGameplayAbility의 클래스 기본값 — Docs/Design/Abilities 6.1절). 행동은
// Ability의 파생 클래스에 있다. 클래스 하나로 값이 다른 능력 여럿을 만든다. 실행에는
// BuildAbilityDefinitionTemplateSet으로 만든 사본을 쓴다.
//
// 예: 강한 베기는 ability = MeleeAttack, parameters = {damage: 40}, abilityTags =
// [Ability.Attack.Heavy], blockAbilities = [Ability.Attack], activation.ignored =
// [State.Stunned]다.
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_ABILITIES_API AbilityDefinition final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit AbilityDefinition(Allocator& allocator) noexcept
        : abilityTags(allocator), cancelAbilities(allocator), blockAbilities(allocator),
          ownedTags(allocator), activation(allocator) {
    }

    // --- 행동 ---

    ROCKS_PROPERTY(Edit, Category = "Ability") ClassRef<Ability> ability;
    // 능력 객체를 만들 때 같은 이름의 필드에 넣는 값이다. 이름은 대소문자를 가리고 종류가 같아야
    // 한다.
    ROCKS_PROPERTY(Edit, Category = "Ability") PropertyBag parameters;
    ROCKS_PROPERTY(Edit, Category = "Ability")
    AbilityInstancing instancing = AbilityInstancing::PerActor;

    // --- 태그 ---

    // 이 능력을 가리키는 태그다. 다른 능력이 막거나 취소할 때와 태그로 시작할 때 본다.
    ROCKS_PROPERTY(Edit, Category = "Tags") tags::TagSet abilityTags;
    // 시작할 때 이 태그를 가진 다른 능력을 취소한다.
    ROCKS_PROPERTY(Edit, Category = "Tags") tags::TagSet cancelAbilities;
    // 도는 동안 이 태그를 가진 능력이 시작하지 못하게 한다.
    ROCKS_PROPERTY(Edit, Category = "Tags") tags::TagSet blockAbilities;
    // 도는 동안 소유자가 갖는 태그다.
    ROCKS_PROPERTY(Edit, Category = "Tags") tags::TagSet ownedTags;

    // --- 시작 ---

    // 소유자의 태그가 맞아야 시작한다.
    ROCKS_PROPERTY(Edit, Category = "Activation") tags::TagRequirements activation;
    // 돌고 있을 때 다시 시작하면 끝내고 새로 시작한다. 꺼져 있으면 시작하지 않는다. PerActor에만
    // 쓴다. 조건은 앞의 것이 도는 채로 본다. 자신의 태그를 blockAbilities로 막는 능력은
    // Ability::SetBlocking(false)를 부른 뒤에만 다시 시작한다.
    ROCKS_PROPERTY(Edit, Category = "Activation") bool retrigger = false;
    // 받자마자 스스로 시작한다. 끝나도 저절로 다시 시작하지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Activation") bool passive = false;
};

} // namespace rocks
