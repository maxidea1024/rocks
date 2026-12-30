#pragma once

#include <Core/Memory/Allocator.h>

namespace rocks {

// Navigation 모듈이 소유한 프로세스 수명 할당기다(쓰는 쪽은 allocator를 넘기지 않는다 —
// Docs/Design/Navigation 2.3절). NavGeometry·NavPath 배열과 NavMesh 내부 상태가 쓴다. 소멸하지 않는
// 정적 저장소라 프로세스가 끝날 때 남은 블록이 있어도 먼저 사라지지 않는다. 스레드 안전하다.
ROCKS_NAVIGATION_API Allocator& NavigationAllocator() noexcept;

} // namespace rocks
