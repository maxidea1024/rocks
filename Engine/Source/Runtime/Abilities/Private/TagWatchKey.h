#pragma once

#include <Abilities/TagWatchKind.h>
#include <Tags/TagId.h>

namespace rocks::detail {

// 태그 감시자가 무엇을 보는지다(AbilitySystemState).
struct TagWatchKey {
    // 비었으면 모든 태그다. 이 모듈의 안쪽만 그렇게 건다.
    tags::TagId tag{};
    TagWatchKind kind = TagWatchKind::Presence;
};

} // namespace rocks::detail
