#pragma once

#include <Abilities/AbilityInstancing.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>
#include <Object/PropertyBag.h>
#include <Tags/ResolvedTagRequirements.h>
#include <Tags/TagIdSet.h>

namespace rocks {

// AbilityDefinition의 실행 사본이다(Docs/Design/Abilities 6.1절). 에셋을 가리키지 않는다.
struct AbilityDefinitionTemplate {
    AbilityDefinitionTemplate(const tags::TagDictionary& dictionary, Allocator& allocator) noexcept
        : name(allocator), abilityTags(dictionary, allocator),
          cancelAbilities(dictionary, allocator), blockAbilities(dictionary, allocator),
          ownedTags(dictionary, allocator), activation(dictionary, allocator) {
    }

    AssetId asset{};
    // 에셋의 이름이다(로그). 이름이 없는 대표 에셋이면 에셋 id다.
    String name;

    // Ability의 파생이고 추상이 아니다.
    TypeId ability{};
    PropertyBag parameters;
    AbilityInstancing instancing = AbilityInstancing::PerActor;

    tags::TagIdSet abilityTags;
    tags::TagIdSet cancelAbilities;
    tags::TagIdSet blockAbilities;
    tags::TagIdSet ownedTags;

    tags::ResolvedTagRequirements activation;
    // PerActor에만 참이다.
    bool retrigger = false;
    bool passive = false;
};

} // namespace rocks
