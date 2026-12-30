#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>

namespace rocks {

class AbilityEffect;

// 능력이 이름으로 적용하는 효과 하나다(Docs/Design/Abilities 6.1절). AbilityDefinition::effects의
// 원소로만 둔다. 효과는 능력의 실행 사본에 함께 들어가므로 따로 읽어 두지 않아도 된다.
//
// 예: 화염구는 effects = [{name: "Burn", effect: FireballBurn}, {name: "Hit", effect:
// FireballHit}]다.
ROCKS_STRUCT()
struct AbilityEffectEntry {
    ROCKS_GENERATED_BODY()

    // Ability::ApplyEffect에 넘기는 이름이다. 한 능력 안에서 겹치지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Effect") Name name;
    ROCKS_PROPERTY(Edit, Category = "Effect") ObjectRef<AbilityEffect> effect;
};

} // namespace rocks
