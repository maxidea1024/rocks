#pragma once

#include "AbilityWatchList.h"

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>

namespace rocks::detail {

// EffectDependency가 바뀌었다고 알릴 붙은 효과들이다.
struct EffectDependencyState {
    // 알림에 딸린 값은 없다.
    struct Change {};

    explicit EffectDependencyState(Allocator& allocator) noexcept : watches(allocator) {
    }

    // 붙은 효과의 번호로 건다. 컴포넌트가 다르면 번호가 같을 수 있지만 번호로 고르지 않는다.
    AbilityWatchList<uint64, Change> watches;
};

} // namespace rocks::detail
