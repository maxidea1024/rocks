#pragma once

#include <Core/Memory/Allocator.h>

// PlumeVm 모듈이 소유한 기본 할당자다(공개 API에 할당자 인자를 두지 않는다). 프로세스 수명이고
// 어느 스레드에서든 쓸 수 있다(병렬 chunk의 register 파일을 worker가 할당한다). 공개
// API가 아니다. 호출 스레드에 ScopedPlumeVmAllocatorOverride가 있으면 그 할당기다(시험).
namespace rocks::detail {

Allocator& PlumeVmAllocator() noexcept;

} // namespace rocks::detail
