#pragma once

#include <Core/Memory/Allocator.h>

namespace rocks {

// Foliage 모듈의 기본 할당기다. 리플렉션 밖에 두는 식생 데이터(인스턴스, 저장 byte)가 쓴다. 정적
// 저장소라 프로세스가 끝날 때까지 살아 있고 스레드 안전하다.
// 예: Array<FoliageInstance> instances(FoliageAllocator());
ROCKS_FOLIAGE_API Allocator& FoliageAllocator() noexcept;

} // namespace rocks
