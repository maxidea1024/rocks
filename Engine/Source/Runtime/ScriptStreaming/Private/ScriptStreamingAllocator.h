#pragma once

#include <Core/Memory/Allocator.h>

// ScriptStreaming 모듈이 소유한 기본 할당자다(공개 API에 할당자 인자를 두지 않는다). 프로세스
// 수명이다. 공개 API가 아니다.
namespace rocks::detail {

Allocator& ScriptStreamingAllocator() noexcept;

} // namespace rocks::detail
