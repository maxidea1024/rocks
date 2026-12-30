#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>

namespace rocks::exchange_detail {

// 교환 rig 변환이 쓰는 번호(노드, 핀, 그래프, 식) 가운데 없는 것이다.
inline constexpr uint32 ExchangeRigNone = NumericLimits<uint32>::Max();

} // namespace rocks::exchange_detail
