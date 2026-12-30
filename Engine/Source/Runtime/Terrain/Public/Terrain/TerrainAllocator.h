#pragma once

#include <Core/Memory/Allocator.h>

namespace rocks {

// Terrain 모듈이 소유한 프로세스 수명 할당기다(쓰는 쪽은 allocator를 넘기지 않는다). 편집 원천
// (TerrainComponentEditData)의 평면 배열과 모듈 안 임시 배열(component 목록 등)이 쓴다. 소멸하지
// 않는 정적 저장소라 프로세스가 끝날 때 남은 블록이 있어도 먼저 사라지지 않는다. 스레드 안전하다.
ROCKS_TERRAIN_API Allocator& TerrainAllocator() noexcept;

// TerrainAllocator의 지금 할당 수·byte다(메모리 보고·누수 확인용). 스레드 안전하다.
// 예: const uint64 live = TerrainAllocatorStats().liveAllocations;
ROCKS_TERRAIN_API AllocationStats TerrainAllocatorStats() noexcept;

} // namespace rocks
