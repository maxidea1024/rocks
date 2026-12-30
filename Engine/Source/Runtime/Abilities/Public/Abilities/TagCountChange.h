#pragma once

#include <Base/Types.h>
#include <Tags/TagId.h>

namespace rocks {

// 태그 하나의 수가 바뀌었다는 알림이다(Docs/Design/Abilities 2.5절). 하위 태그의 수도 든다.
struct TagCountChange {
    tags::TagId tag{};
    // 앞에 알린 수다.
    uint32 old = 0;
    uint32 now = 0;

    // 태그가 생겼거나 사라졌는지다.
    constexpr bool ChangesPresence() const noexcept {
        return (old == 0) != (now == 0);
    }
};

} // namespace rocks
