#pragma once

#include <Core/Memory/Allocator.h>

namespace rocks::detail {

// Ignis 모듈 기본 allocator다(쓰는 쪽 API에 allocator 인자를 두지 않는다). 여러 스레드에서 함께
// 할당·해제할 수 있다(ParallelFor helper가 쓴다). 프로세스 끝까지 산다.
Allocator& IgnisAllocator() noexcept;

} // namespace rocks::detail
