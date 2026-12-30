#pragma once

#include "ExchangeRigNodeTable.h"

#include <Core/Containers/Span.h>

namespace rocks::exchange_detail {

// 컨트롤과 채널의 값과 모양을 다루고 만들기에서 요소를 더하는 UE 노드의 대응이다.
Span<const ExchangeRigTableText> ExchangeRigControlTables() noexcept;

} // namespace rocks::exchange_detail
