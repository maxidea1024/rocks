#pragma once

#include <Core/Memory/Allocator.h>

namespace rocks::detail {

// WorldIntegration이 스스로 만드는 객체(SceneMaterialInstance 등)의 할당자다. 프로세스가 끝날
// 때까지 살아 있다.
Allocator& WorldIntegrationAllocator() noexcept;

} // namespace rocks::detail
