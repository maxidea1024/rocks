#pragma once

#include <Abilities/AbilityInputStart.h>
#include <Abilities/AbilityInstancing.h>
#include <Abilities/AbilityTriggerKind.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>
#include <Object/PropertyBag.h>
#include <Tags/ResolvedTagRequirements.h>
#include <Tags/TagId.h>
#include <Tags/TagIdSet.h>

namespace rocks {

// AbilityDefinition의 실행 사본이다(Docs/Design/Abilities 6.1절). 에셋을 가리키지 않는다. 효과는 이
// 값이 든 AbilityTemplateSet 안의 번호다.
struct AbilityDefinitionTemplate {
    struct NamedEffect {
        Name name{};
        uint32 effect = 0;
    };

    struct Trigger {
        AbilityTriggerKind kind = AbilityTriggerKind::Event;
        tags::TagId tag{};
    };

    AbilityDefinitionTemplate(const tags::TagDictionary& dictionary, Allocator& allocator) noexcept
        : name(allocator), effects(allocator), abilityTags(dictionary, allocator),
          cancelAbilities(dictionary, allocator), blockAbilities(dictionary, allocator),
          ownedTags(dictionary, allocator), activation(dictionary, allocator),
          source(dictionary, allocator), target(dictionary, allocator), triggers(allocator),
          cooldownTags(dictionary, allocator), cooldownBlocks(dictionary, allocator),
          extraCues(dictionary, allocator) {
    }

    AssetId asset{};
    // 에셋의 이름이다(로그). 이름이 없는 대표 에셋이면 에셋 id다.
    String name;

    // Ability의 파생이고 추상이 아니다.
    TypeId ability{};
    PropertyBag parameters;
    // 이름은 겹치지 않는다.
    Array<NamedEffect> effects;
    AbilityInstancing instancing = AbilityInstancing::PerActor;

    tags::TagIdSet abilityTags;
    tags::TagIdSet cancelAbilities;
    tags::TagIdSet blockAbilities;
    tags::TagIdSet ownedTags;

    tags::ResolvedTagRequirements activation;
    // 이벤트로 시작할 때만 본다.
    tags::ResolvedTagRequirements source;
    tags::ResolvedTagRequirements target;
    // 태그는 겹치지 않는다.
    Array<Trigger> triggers;
    AbilityInputStart inputStart = AbilityInputStart::OnPressed;
    // PerActor에만 참이다.
    bool retrigger = false;
    bool passive = false;

    // 즉시 효과이고 더하는 변경만 있다.
    Optional<uint32> cost;
    // 태그를 주는, 붙는 효과다.
    Optional<uint32> cooldown;
    // cooldown에 더하는 태그다. 그 효과가 이미 주는 것은 없다.
    tags::TagIdSet cooldownTags;
    // 이 가운데 하나라도 가진 소유자는 대기 중이다. cooldown이 주는 태그와 cooldownTags를 합친
    // 것이다.
    tags::TagIdSet cooldownBlocks;

    // 능력의 코드가 보내는 연출 신호다.
    tags::TagIdSet extraCues;
};

} // namespace rocks
