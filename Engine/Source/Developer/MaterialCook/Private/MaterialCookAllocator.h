#pragma once

#include <Core/Memory/Allocator.h>

// MaterialCook 모듈 안에서 함께 쓰는 allocator다. 공개 API가 아니다.
namespace rocks::detail {

// 모듈이 소유한 기본 allocator다(공개 API에 allocator 인자를 두지 않는다). 프로세스 수명이고 어느
// 스레드에서든 쓸 수 있다 — 다른 스레드(셰이더 공급자)가 쥔 묶음 snapshot도 이것으로 잡는다.
Allocator& MaterialCookAllocator() noexcept;

} // namespace rocks::detail
