#pragma once

#include <Base/NumericLimits.h>
#include <Base/TypeTraits.h>
#include <Core/Math/MathUtility.h>

namespace rocks::streaming {

// 부호 없는 두 정수를 더한다. 넘치면 형식의 가장 큰 값이다. 제한이 없는 메모리 크기를 가장 큰
// 값으로 나타내므로, 거기에 더해도 "제한 없음"으로 남는다.
//
// 사용 예:
//   const uint64 used = streaming::AddSaturated(residentBytes, promisedBytes);
template <typename Unsigned>
constexpr Unsigned AddSaturated(Unsigned left, Unsigned right) noexcept {
    static_assert(!IsSignedV<Unsigned>, "AddSaturated needs an unsigned type");
    return static_cast<Unsigned>(
        left + math::Min(right, static_cast<Unsigned>(NumericLimits<Unsigned>::Max() - left)));
}

} // namespace rocks::streaming
