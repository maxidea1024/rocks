#pragma once

#include <Abilities/AttributeInitial.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>
#include <Tags/TagId.h>

namespace rocks {

// AbilityKit 에셋 하나의 실행 값이다(Docs/Design/Abilities 11.2.1절). 효과와 능력은 이것이 든
// AbilityTemplateSet 안의 번호로 가리킨다.
struct AbilityKitTemplate {
    struct Set {
        explicit Set(Allocator& allocator) noexcept : initial(allocator) {
        }

        TypeId type{};
        Array<AttributeInitial> initial;
    };

    struct Effect {
        uint32 effect = 0;
        float level = 1.0f;
    };

    struct Ability {
        uint32 ability = 0;
        float level = 1.0f;
        // 입력을 듣지 않으면 비었다.
        tags::TagId inputTag{};
    };

    explicit AbilityKitTemplate(Allocator& allocator) noexcept
        : name(allocator), sets(allocator), effects(allocator), abilities(allocator) {
    }

    AssetId asset{};
    // 로그에 적는 이름이다. AbilityEffectTemplate::name과 같은 규칙이다.
    String name;
    Array<Set> sets;
    Array<Effect> effects;
    Array<Ability> abilities;
};

} // namespace rocks
