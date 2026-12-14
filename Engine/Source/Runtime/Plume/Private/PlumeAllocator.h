#pragma once

#include <Core/Memory/Allocator.h>

// Plume 모듈이 소유한 기본 할당자다(공개 API에 할당자 인자를 두지 않는다). 프로세스 수명이고
// 어느 스레드에서든 쓸 수 있다(인스턴스 묶음의 작업 스레드가 입자 버퍼를 할당한다). 공개
// API가 아니다.
namespace rocks::detail {

Allocator& PlumeAllocator() noexcept;

} // namespace rocks::detail
