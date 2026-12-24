#pragma once

#include <Base/Guid.h>
#include <Tags/TagId.h>

namespace rocks {

// AbilityInputMap 항목 하나의 실행 값이다(Docs/Design/Abilities 6.7절).
struct AbilityInputTemplate {
    // 액션의 실효 id다.
    Guid action{};
    tags::TagId tag{};
};

} // namespace rocks
