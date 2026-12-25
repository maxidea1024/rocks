#pragma once

#include <Core/Memory/Allocator.h>

namespace rocks::editor {

// 셰이더 공급자에게 넘기는 묶음과 물음을 잡는 allocator다. 프로세스가 끝날 때까지 산다: 공급자의
// 스레드가 개발 묶음 표나 명령 수 표에서 꺼낸 것을 창과 모듈보다 오래 쥘 수 있다
// (DevelopmentMaterialBundles.h와 DevelopmentShaderStatistics.h의 수명 규칙). 어느 스레드에서나
// 쓴다.
Allocator& MaterialShaderAllocator() noexcept;

} // namespace rocks::editor
