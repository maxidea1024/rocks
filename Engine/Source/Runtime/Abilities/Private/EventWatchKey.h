#pragma once

#include <Tags/TagId.h>

namespace rocks::detail {

// 이벤트 감시자가 무엇을 듣는지다(AbilitySystemState).
struct EventWatchKey {
    tags::TagId tag{};
    // 거짓이면 하위 태그의 이벤트도 듣는다.
    bool exact = false;
};

} // namespace rocks::detail
