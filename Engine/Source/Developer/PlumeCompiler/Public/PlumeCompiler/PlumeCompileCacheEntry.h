#pragma once

#include <Core/Containers/Array.h>

// 컴파일 캐시 원소 하나다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.11-Composition.ko.md
// PU4e4b). format은 결과 형식 byte(WritePlumeCompiledSystemData — 실패한 컴파일이면 빈 배열),
// messages는 메시지 byte(WritePlumeCompileMessages)다. 즉시 상수 값과 무관하다(rapidIteration이면
// 값 없이 컴파일한 결과 — 값은 꺼낸 뒤 ApplyPlumeLiveConstantValues가 입힌다).
//
// 사용 예:
//   PlumeCompileCacheEntry entry;
//   auto written = WritePlumeCompileMessages(messages, names, entry.messages);
//   if (written) { (void)cache.Store(key, entry); }
//
// 수명: 값 타입이다(옮길 수 있고 복사할 수 없다 — 복사는 TryAppend로 한다).
namespace rocks {

struct ROCKS_PLUMECOMPILER_API PlumeCompileCacheEntry {
    PlumeCompileCacheEntry() noexcept;
    PlumeCompileCacheEntry(PlumeCompileCacheEntry&& other) noexcept = default;
    PlumeCompileCacheEntry& operator=(PlumeCompileCacheEntry&& other) noexcept = default;
    PlumeCompileCacheEntry(const PlumeCompileCacheEntry&) = delete;
    PlumeCompileCacheEntry& operator=(const PlumeCompileCacheEntry&) = delete;

    Array<uint8> format;
    Array<uint8> messages;
};

} // namespace rocks
