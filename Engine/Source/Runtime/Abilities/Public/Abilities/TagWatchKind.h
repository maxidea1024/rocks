#pragma once

#include <Base/Types.h>

namespace rocks {

// AbilitySystemComponent::WatchTag가 언제 부를지다(UE EGameplayTagEventType).
enum class TagWatchKind : uint8 {
    // 태그가 생기거나 사라질 때만.
    Presence,
    // 수가 바뀔 때마다.
    Count,
};

} // namespace rocks
