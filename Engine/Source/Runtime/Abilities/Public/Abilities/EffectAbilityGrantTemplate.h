#pragma once

#include <Abilities/EffectAbilityRemoval.h>
#include <Abilities/LeveledValueTemplate.h>
#include <Base/Types.h>
#include <Tags/TagId.h>

namespace rocks {

// EffectAbilityGrant의 실행 값이다(Docs/Design/Abilities 5.9절).
struct EffectAbilityGrantTemplate {
    // 같은 AbilityTemplateSet 안의 능력 번호다.
    uint32 ability = 0;
    LeveledValueTemplate level{};
    EffectAbilityRemoval removal = EffectAbilityRemoval::Cancel;
    tags::TagId inputTag{};
};

} // namespace rocks
