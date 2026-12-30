#pragma once

#include <Core/Hash/ContentHash.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <PlumeCompiler/PlumeCompileCacheEntry.h>

// 시스템 컴파일 결과 캐시 interface다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.11-Composition.ko.md PU4e4 — UE FNiagaraVMExecutableDataId로 찾는 DDC와 같은 역할). 키는
// ComputePlumeSystemCompileKey다. 편집기는 PlumeMemoryCompileCache를, 쿠킹은 에셋 너겟 저장소
// 위 구현을 쓴다. 캐시는 가속일 뿐이다: 실패는 CompilePlumeSystemCached가 Warning 로그를 남기고
// 컴파일로 이어간다.
//
// 사용 예:
//   class NuggetPlumeCache final : public PlumeCompileCache {
//   public:
//       Result<Optional<PlumeCompileCacheEntry>> Find(const ContentHash& key) noexcept override;
//       Result<void> Store(const ContentHash& key,
//                          const PlumeCompileCacheEntry& entry) noexcept override;
//   };
//
// 스레드: 구현은 여러 worker가 함께 불러도 되어야 한다(편집기 컴파일은 worker에서 돈다 — 6.8절).
namespace rocks {

class PlumeCompileCache {
public:
    virtual ~PlumeCompileCache() noexcept = default;

    // key의 원소 사본이다. 없으면 빈 Optional이다(오류 아님).
    // 오류: 저장소 오류(구현 몫 — 예: IoError), 할당 실패 OutOfMemory.
    virtual Result<Optional<PlumeCompileCacheEntry>> Find(const ContentHash& key) noexcept = 0;

    // key에 entry 사본을 둔다(같은 키가 있으면 바꾼다).
    // 오류: 저장할 수 없음(구현 몫 — 예: 예산보다 큰 원소 CapacityExceeded), 할당 실패.
    virtual Result<void> Store(const ContentHash& key,
                               const PlumeCompileCacheEntry& entry) noexcept = 0;
};

} // namespace rocks
