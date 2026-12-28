#pragma once

#include <Core/Memory/Allocator.h>

namespace rocks::editor {

// 이 모듈의 임시 배열과 속성 창의 배치가 쓰는 프로세스 수명 할당기다. 소멸하지 않는 정적 저장소라
// 모듈이 내려갈 때 남은 블록이 있어도 먼저 사라지지 않는다. 스레드 안전하다.
Allocator& VirtualTextureEditorAllocator() noexcept;

} // namespace rocks::editor
