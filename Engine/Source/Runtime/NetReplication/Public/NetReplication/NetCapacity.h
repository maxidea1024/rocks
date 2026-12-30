#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Result.h>

namespace rocks::net {

// 객체의 자리 needed개가 필요할 때 잡을 용량이다. 객체 수를 따라가는 배열이 저마다 자라면 연결마다
// 남는 자리가 쌓이므로 모두 이 하나를 따른다(Docs/Design/GameNetworking 7.34절). needed는 limit을
// 넘지 않아야 한다.
//
// 사용 예:
//   const uint32 capacity = NetGrownCapacity(covered_, needed, maxObjects_);
//   ROCKS_TRY(NetTryGrowTo(flags_, capacity));
//   covered_ = capacity; // 모두 성공한 뒤에
constexpr uint32 NetGrownCapacity(uint32 covered, uint32 needed, uint32 limit) noexcept {
    constexpr uint32 LeastGrowth = 256;
    if (needed <= covered) {
        return covered;
    }

    const uint32 growth = math::Max(covered / 8, LeastGrowth);
    return math::Max(needed, growth < limit - covered ? covered + growth : limit);
}

// 배열을 size칸으로 늘린다. 용량도 꼭 그만큼이다. 줄이지 않는다. 오류: OutOfMemory(그대로다).
template <typename T>
Result<void> NetTryGrowTo(Array<T>& array, usize size) noexcept {
    if (array.Size() >= size) {
        return Result<void>::Success();
    }

    auto reserved = array.TryReserve(size);
    return reserved ? array.TryResize(size) : Move(reserved);
}

} // namespace rocks::net
