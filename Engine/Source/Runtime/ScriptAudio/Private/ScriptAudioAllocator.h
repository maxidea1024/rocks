#pragma once

#include <Core/Memory/Allocator.h>

// ScriptAudio 모듈이 소유한 기본 할당자다(공개 API에 할당자 인자를 두지 않는다). 프로세스 수명이고
// 어느 스레드에서든 쓸 수 있다(재생 스냅숏은 오디오 제어 쪽에서 마지막으로 놓일 수 있다). 공개
// API가 아니다.
namespace rocks::detail {

Allocator& ScriptAudioAllocator() noexcept;

} // namespace rocks::detail
