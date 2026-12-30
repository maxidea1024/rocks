#pragma once

#include "ExchangeRigNodeTable.h"

#include <Core/Containers/Span.h>

namespace rocks::exchange_detail {

// 요소의 변환, 부모, 찾기, pose, 커브, 메타데이터, 모듈을 다루는 UE 노드의 대응이다.
Span<const ExchangeRigTableText> ExchangeRigHierarchyTables() noexcept;

} // namespace rocks::exchange_detail
