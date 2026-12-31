#pragma once

#include "ExchangeRigNodeTable.h"

#include <Core/Containers/Span.h>

namespace rocks::exchange_detail {

// 구속, 겨누기, IK, 사슬, 흔들림과 스프링을 다루는 UE 노드의 대응이다.
Span<const ExchangeRigTableText> ExchangeRigSolverTables() noexcept;

} // namespace rocks::exchange_detail
