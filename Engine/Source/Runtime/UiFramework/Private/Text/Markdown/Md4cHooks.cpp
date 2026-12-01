// md4c 할당 hook이다(Engine/Source/ThirdParty/Md4c/Md4cGlue.c가 malloc·realloc·free를 이 이름으로
// 바꾼다 — Docs/Design/UiToolkit 28.1절). Md4c를 링크하는 모듈이 정의하며, 모두 Core
// LibraryHeap(프로세스 수명 Rocks 할당기)을 지난다. 시험은 스레드별 카운트다운으로 실패를 주입한다
// (Md4cFaults.h — MarkdownTestAccess).
#include "Md4cFaults.h"

#include <Core/Memory/LibraryHeap.h>
#include <stddef.h>

namespace {

thread_local rocks::usize Md4cAllocationsLeft = rocks::MaxSize;

// 주입 중이면 하나를 쓰고, 다 썼으면 거짓(실패시킨다)이다.
bool Md4cAllocationAllowed() noexcept {
    if (Md4cAllocationsLeft == rocks::MaxSize) {
        return true;
    }

    if (Md4cAllocationsLeft == 0) {
        return false;
    }

    --Md4cAllocationsLeft;
    return true;
}

} // namespace

extern "C" void* RocksMd4cMalloc(size_t size) {
    return Md4cAllocationAllowed() ? rocks::LibraryHeapAllocate(size) : nullptr;
}

extern "C" void* RocksMd4cRealloc(void* memory, size_t size) {
    return Md4cAllocationAllowed() ? rocks::LibraryHeapReallocate(memory, size) : nullptr;
}

extern "C" void RocksMd4cFree(void* memory) {
    rocks::LibraryHeapFree(memory);
}

namespace rocks::ui::detail {

usize& ThisThreadMd4cAllocationsLeft() noexcept {
    return Md4cAllocationsLeft;
}

} // namespace rocks::ui::detail
