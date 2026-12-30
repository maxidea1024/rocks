#pragma once

#include "ExchangeRigNodeTable.h"

#include <Core/Containers/Span.h>

namespace rocks::exchange_detail {

// 스플라인을 만들고 읽고 따라가는 UE 노드의 대응이다.
Span<const ExchangeRigTableText> ExchangeRigSplineTables() noexcept;

} // namespace rocks::exchange_detail
