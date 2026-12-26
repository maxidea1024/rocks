#pragma once

#include <Abilities/AbilityEffectEntry.h>
#include <Abilities/AbilityInputStart.h>
#include <Abilities/AbilityInstancing.h>
#include <Abilities/AbilityTrigger.h>
#include <AssetRuntime/Package.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/ClassRef.h>
#include <Object/ObjectRefs.h>
#include <Object/PropertyBag.h>
#include <Object/StructRefArray.h>
#include <Tags/Tag.h>
#include <Tags/TagRequirements.h>

namespace rocks {

class Ability;
class AbilityEffect;

// 능력의 데이터다(UE UGameplayAbility의 클래스 기본값 — Docs/Design/Abilities 6.1절). 행동은
// Ability의 파생 클래스에 있다. 클래스 하나로 값이 다른 능력 여럿을 만든다. 실행에는
// BuildAbilityDefinitionTemplateSet으로 만든 사본을 쓴다.
//
// 예: 강한 베기는 ability = MeleeAttack, parameters = {damage: 40}, abilityTags =
// [Ability.Attack.Heavy], blockAbilities = [Ability.Attack], activation.ignored =
// [State.Stunned]다.
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS(ScriptType)
class ROCKS_ABILITIES_API AbilityDefinition final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit AbilityDefinition(Allocator& allocator) noexcept
        : effects(allocator), abilityTags(allocator), cancelAbilities(allocator),
          blockAbilities(allocator), ownedTags(allocator), cooldownTags(allocator),
          activation(allocator), source(allocator), target(allocator), triggers(allocator),
          extraCues(allocator) {
    }

    // --- 행동 ---

    ROCKS_PROPERTY(Edit, Category = "Ability") ClassRef<Ability> ability;
    // 능력 객체를 만들 때 같은 이름의 필드에 넣는 값이다. 이름은 대소문자를 가리고 종류가 같아야
    // 한다.
    ROCKS_PROPERTY(Edit, Category = "Ability") PropertyBag parameters;
    // 능력이 Ability::ApplyEffect에 이름을 넘겨 적용하는 효과다.
    ROCKS_PROPERTY(Edit, Category = "Ability") StructRefArray<AbilityEffectEntry> effects;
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

    // --- 비용과 재사용 대기 ---

    // Ability::Commit이 자신에게 적용하는 즉시 효과다. 변경은 더하기만 쓴다. 지금 값에 더해 0보다
    // 작아지면 시작하지 않는다. 비면 공짜다.
    ROCKS_PROPERTY(Edit, Category = "Cost") ObjectRef<AbilityEffect> cost;
    // Ability::Commit이 자신에게 붙이는 효과다. 이 효과가 주는 태그를 가진 동안 시작하지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Cost") ObjectRef<AbilityEffect> cooldown;
    // 이 능력이 붙이는 cooldown에만 더하는 태그다. 효과 하나를 여러 능력이 나눠 쓸 때 능력마다 다른
    // 태그를 준다. 예: 효과는 GenericCooldown이고 cooldownTags는 [Cooldown.Dash]다.
    ROCKS_PROPERTY(Edit, Category = "Cost") tags::TagSet cooldownTags;

    // --- 시작 ---

    // 소유자의 태그가 맞아야 시작한다.
    ROCKS_PROPERTY(Edit, Category = "Activation") tags::TagRequirements activation;
    // 이벤트를 받아 시작할 때, 일으킨 쪽과 당한 쪽의 태그도 맞아야 한다(AbilityEventData). 태그로
    // 시작하거나 코드가 이벤트 없이 시작하면 보지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Activation") tags::TagRequirements source;
    ROCKS_PROPERTY(Edit, Category = "Activation") tags::TagRequirements target;
    // 스스로 시작하는 까닭이다. 하나라도 맞으면 시작을 해 본다. 같은 태그는 한 번만 적고,
    // TagAdded와 TagPresent에는 한 태그와 그 상위 태그를 함께 적지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Activation") Array<AbilityTrigger> triggers;
    // 받을 때 정한 inputTag를 누르면 시작할지다(6.7절).
    ROCKS_PROPERTY(Edit, Category = "Activation")
    AbilityInputStart inputStart = AbilityInputStart::OnPressed;
    // 돌고 있을 때 다시 시작하면 끝내고 새로 시작한다. 꺼져 있으면 시작하지 않는다. PerActor에만
    // 쓴다. 조건은 앞의 것이 도는 채로 본다. 자신의 태그를 blockAbilities로 막는 능력은
    // Ability::SetBlocking(false)를 부른 뒤에만 다시 시작한다.
    ROCKS_PROPERTY(Edit, Category = "Activation") bool retrigger = false;
    // 받자마자 스스로 시작한다. 끝나도 저절로 다시 시작하지 않는다. TagPresent와 함께 쓰지 못한다.
    ROCKS_PROPERTY(Edit, Category = "Activation") bool passive = false;

    // --- 연출 ---

    // 능력의 코드가 보내는 연출 신호의 태그다. 능력을 읽을 때 그 연출의 이펙트와 소리를 미리 읽는다
    // (8.5절). 적지 않아도 나지만 처음 한 번이 늦을 수 있다. 효과의 cues에 있는 태그는 적지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Cues") tags::TagSet extraCues;
};

} // namespace rocks
