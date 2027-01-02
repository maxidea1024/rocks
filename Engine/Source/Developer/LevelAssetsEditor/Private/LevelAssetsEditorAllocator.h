#pragma once

#include <Core/Memory/Allocator.h>

namespace rocks::detail {

// LevelAssetsEditor 모듈 기본 allocator다(allocator 인자를 받지 않는 API가 쓴다). 여러 스레드에서
// 함께 할당·해제할 수 있다. 프로세스 끝까지 산다.
Allocator& LevelAssetsEditorAllocator() noexcept;

} // namespace rocks::detail
