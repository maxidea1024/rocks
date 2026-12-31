#pragma once

#include <Core/Memory/Allocator.h>

namespace rocks::detail {

// PlumeMousePositionSample 모듈의 할당자다(실행 객체 — 정적 저장소, 소멸하지 않는다).
Allocator& PlumeMousePositionAllocator() noexcept;

} // namespace rocks::detail
