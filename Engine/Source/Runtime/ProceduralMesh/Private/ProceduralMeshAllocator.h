#pragma once

#include <Core/Memory/Allocator.h>

namespace rocks::detail {

// 작업 스레드가 쓰는 값의 allocator다. 여러 스레드에서 쓸 수 있고 프로세스가 끝날 때까지 산다.
Allocator& ProceduralMeshAllocator() noexcept;

} // namespace rocks::detail
