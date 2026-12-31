#pragma once

#include <Base/Types.h>
#include <Core/Math/MathUtility.h>

namespace rocks::render {

// GPU가 채우는 목록에 wanted개를 담도록 두 배씩 늘린 용량이다. limit(최소 1)을 넘지 않는다.
// wanted가 limit보다 크면 full을 세우고, 아니면 건드리지 않는다.
//
// 사용 예:
//   bool full = false;
//   capacity_ = GrownListCapacity(capacity_, counted, MaxItems, full);
inline uint32 GrownListCapacity(uint32 capacity, uint32 wanted, uint32 limit, bool& full) noexcept {
    uint64 grown = math::Max(capacity, 1u);
    while (grown < wanted) {
        grown *= 2;
    }

    full = full || wanted > limit;
    return static_cast<uint32>(math::Min(grown, uint64{math::Max(limit, 1u)}));
}

} // namespace rocks::render
