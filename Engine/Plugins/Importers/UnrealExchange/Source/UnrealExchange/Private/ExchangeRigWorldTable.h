#pragma once

#include "ExchangeRigNodeTable.h"

#include <Core/Containers/Span.h>

namespace rocks::exchange_detail {

// 충돌을 묻는 노드와 화면이나 로그에만 내보내는 UE 노드의 대응이다.
Span<const ExchangeRigTableText> ExchangeRigWorldTables() noexcept;

} // namespace rocks::exchange_detail
