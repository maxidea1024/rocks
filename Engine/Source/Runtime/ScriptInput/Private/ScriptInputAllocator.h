#pragma once

#include <Core/Memory/Allocator.h>

// ScriptInput 모듈이 소유한 기본 할당자다(공개 API에 할당자 인자를 두지 않는다). 프로세스 수명이고
// 어느 스레드에서든 쓸 수 있다(입력 phase 콜백·묶음 표). 공개 API가 아니다.
namespace rocks::detail {

Allocator& ScriptInputAllocator() noexcept;

} // namespace rocks::detail
