#pragma once

#include "ExchangeRigNodeTable.h"

#include <Core/Containers/Span.h>

namespace rocks::exchange_detail {

// 수, 벡터, 회전, 시간, 이름을 셈하는 RigVM 노드의 대응이다(Docs/Design/UnrealExchange 28.8절).
Span<const ExchangeRigTableText> ExchangeRigMathTables() noexcept;

} // namespace rocks::exchange_detail
