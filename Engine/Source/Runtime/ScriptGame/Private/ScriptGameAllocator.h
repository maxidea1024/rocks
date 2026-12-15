#pragma once

#include <Core/Memory/Allocator.h>

namespace rocks::detail {

// ScriptGame 모듈이 소유한 기본 allocator다(쓰는 쪽 API가 allocator 인자를 받지 않는다 — 읽은
// 프로그램·모듈 저장소). 프로세스 수명이고 스레드 안전하다(시스템 allocator). 소멸하지 않는다: 정적
// 소멸 순서와 무관하게 끝까지 산다.
Allocator& ScriptGameAllocator() noexcept;

} // namespace rocks::detail
