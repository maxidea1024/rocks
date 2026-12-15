#pragma once

#include <Core/Containers/HashMap.h>
#include <Core/Hash/TypeHash.h>
#include <Platform/Sync.h>
#include <PlumeCompiler/PlumeCompileCache.h>

// 메모리 컴파일 캐시다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.11-Composition.ko.md
// PU4e4b — 편집기가 쓴다). 원소 크기(형식 + 메시지 byte)의 합이 byteBudget을 넘으면 가장 오래 안
// 쓴 원소부터 버린다(Find 적중과 Store가 쓴 차례를 올린다).
//
// 사용 예:
//   constexpr usize EditorPlumeCacheBytes = 64u << 20;
//   PlumeMemoryCompileCache cache(EditorPlumeCacheBytes);
//   auto compiled = CompilePlumeSystemCached(request, cache);
//
// 인자: byteBudget은 원소 크기 합의 상한이다.
// 오류: Store에서 byteBudget보다 큰 원소는 저장하지 않고 CapacityExceeded, 할당 실패 OutOfMemory.
// 스레드: 모든 함수를 여러 스레드가 함께 불러도 된다(잠금 하나로 지킨다 — Find의 원소 사본도
// 잠금 안에서 만든다). 버리기는 원소마다 모두 훑으므로(O(n)) 편집기 시스템 수(수백) 규모를
// 전제한다.
namespace rocks {

class ROCKS_PLUMECOMPILER_API PlumeMemoryCompileCache final : public PlumeCompileCache {
public:
    explicit PlumeMemoryCompileCache(usize byteBudget) noexcept;
    PlumeMemoryCompileCache(const PlumeMemoryCompileCache&) = delete;
    PlumeMemoryCompileCache& operator=(const PlumeMemoryCompileCache&) = delete;

    Result<Optional<PlumeCompileCacheEntry>> Find(const ContentHash& key) noexcept override;
    Result<void> Store(const ContentHash& key,
                       const PlumeCompileCacheEntry& entry) noexcept override;

    // 원소 수와 원소 크기 합이다(시험·진단용).
    usize EntryCount() const noexcept;
    usize ByteCount() const noexcept;

private:
    // 원소와 쓴 차례 번호다.
    struct Slot {
        PlumeCompileCacheEntry entry;
        uint64 use = 0;
    };

    // 원소 크기 합이 budget 이하가 될 때까지 가장 오래 안 쓴 원소를 버린다(mutex_ 아래).
    void EvictTo(usize budget) noexcept;

    mutable platform::Mutex mutex_;
    usize byteBudget_ = 0;
    usize byteCount_ = 0;
    uint64 nextUse_ = 0;
    HashMap<ContentHash, Slot, SeededHash<ContentHash>> slots_;
};

} // namespace rocks
