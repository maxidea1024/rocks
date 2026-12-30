// Recast·Detour 프로세스 hook(Docs/Design/Navigation 2.3절).
#include "RecastRuntime.h"

#include <Core/Memory/LibraryHeap.h>
#include <Platform/Fatal.h>
#include <stdio.h>

#include <DetourAlloc.h>
#include <DetourAssert.h>
#include <RecastAlloc.h>
#include <RecastAssert.h>

namespace rocks::navigation {

namespace {

// assert 실패 Fatal 문구 버퍼 크기(byte)다.
constexpr usize AssertMessageBytes = 1024;

void* RecastAllocate(size_t size, rcAllocHint) {
    return LibraryHeapAllocate(size);
}

void* DetourAllocate(size_t size, dtAllocHint) {
    return LibraryHeapAllocate(size);
}

void HeapFree(void* block) {
    LibraryHeapFree(block);
}

#ifndef NDEBUG
[[noreturn]] void AssertFailed(const char* library, const char* expression, const char* file,
                               int line) {
    // Rocks assert와 같이 프로세스를 멈춘다(물리 Jolt hook과 같다).
    char text[AssertMessageBytes];
    snprintf(text, sizeof(text), "%s assertion failed: %s at %s:%d", library,
             expression != nullptr ? expression : "", file != nullptr ? file : "", line);
    platform::Fatal(text);
}

void RecastAssertFailed(const char* expression, const char* file, int line) {
    AssertFailed("Recast", expression, file, line);
}

void DetourAssertFailed(const char* expression, const char* file, int line) {
    AssertFailed("Detour", expression, file, line);
}
#endif

bool InstallHooks() noexcept {
    rcAllocSetCustom(RecastAllocate, HeapFree);
    dtAllocSetCustom(DetourAllocate, HeapFree);
#ifndef NDEBUG
    rcAssertFailSetCustom(RecastAssertFailed);
    dtAssertFailSetCustom(DetourAssertFailed);
#endif
    return true;
}

} // namespace

void EnsureRecastRuntime() noexcept {
    // 지역 정적 초기화는 스레드 안전하고 한 번만 돈다.
    static const bool installed = InstallHooks();
    (void)installed;
}

} // namespace rocks::navigation
