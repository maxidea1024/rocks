#pragma once

#include <Abilities/AbilityInputUse.h>
#include <Base/Guid.h>
#include <Tags/TagId.h>

namespace rocks {

// AbilityInputMap이 듣는 액션 하나의 실행 값이다(Docs/Design/Abilities 6.7절).
struct AbilityInputTemplate {
    // 액션의 실효 id다.
    Guid action{};
    AbilityInputUse use = AbilityInputUse::Ability;
    // use가 Ability일 때만 있다.
    tags::TagId tag{};
};

} // namespace rocks
