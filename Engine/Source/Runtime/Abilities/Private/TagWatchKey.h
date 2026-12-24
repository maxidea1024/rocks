#pragma once

#include <Abilities/TagWatchKind.h>
#include <Tags/TagId.h>

namespace rocks::detail {

// 태그 감시자가 무엇을 보는지다(AbilitySystemState).
struct TagWatchKey {
    tags::TagId tag{};
    TagWatchKind kind = TagWatchKind::Presence;
};

} // namespace rocks::detail
