#pragma once

#include <PlumeCompiler/PlumeCompileCache.h>

// 저장하지 않는 Plume 컴파일 캐시다(Docs/Design/Plume/08-Simulation/
// 08.22-Pu5hWorldAndComponent.ko.md 8.22.12절 PU5h3b2 — 너겟 캐시가 없는 쿠킹). Find는 늘 없음,
// Store는 아무것도 하지 않는다.
//
// 사용 예:
//   PlumeNoStoreCompileCache none;
//   auto compiled = CompilePlumeSystemCached(inputs.Request(), none);
namespace rocks {

class PlumeNoStoreCompileCache final : public PlumeCompileCache {
public:
    Result<Optional<PlumeCompileCacheEntry>> Find(const ContentHash& key) noexcept override {
        (void)key;
        return Result<Optional<PlumeCompileCacheEntry>>::Success(
            Optional<PlumeCompileCacheEntry>());
    }

    Result<void> Store(const ContentHash& key,
                       const PlumeCompileCacheEntry& entry) noexcept override {
        (void)key;
        (void)entry;
        return Result<void>::Success();
    }
};

} // namespace rocks
