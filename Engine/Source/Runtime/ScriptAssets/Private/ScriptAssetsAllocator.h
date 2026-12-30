#pragma once

#include <Core/Memory/Allocator.h>

// ScriptAssets 모듈이 소유한 기본 할당자다(공개 API에 할당자 인자를 두지 않는다). 프로세스 수명이고
// 어느 스레드에서든 쓸 수 있다(요청·에셋 표, 로드 callback). 공개 API가 아니다.
namespace rocks::detail {

Allocator& ScriptAssetsAllocator() noexcept;

} // namespace rocks::detail
