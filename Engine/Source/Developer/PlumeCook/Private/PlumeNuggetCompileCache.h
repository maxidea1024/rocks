#pragma once

#include <AssetNugget/NuggetCache.h>
#include <AssetNugget/NuggetKey.h>
#include <Core/Error.h>
#include <Core/Hash/ContentHash.h>
#include <PlumeCompiler/PlumeCompileCache.h>

// 에셋 너겟 위의 Plume 컴파일 캐시다(Docs/Design/Plume/08-Simulation/
// 08.22-Pu5hWorldAndComponent.ko.md 8.22.12절 PU5h3b2, PUD180 — bucket plume, 값 0 형식 byte·1
// 메시지 byte). 너겟 키는 공통 머리(처리기 정체성·프로젝트 세대)와 컴파일 키 digest다.
//
// 두 방식이 있다. 보통 방식에서 Find는 Get 적중 값을 돌려주고 Store는 Put한다. 적중한 키를 다시
// Store하면(손상 원소를 다시 컴파일한 경우) 먼저 Reject한다. 대조 방식(verify — AssetSystem
// 10.2절 결정 12)에서 Find는 늘 없음이라 컴파일하고, Store는 Put해 Conflict면 불일치, Exists면
// Get한 값과 byte로 대조해 다르면 불일치다.
//
// 캐시 실패는 FirstError에 남기고 놓친 것으로 다룬다(CompilePlumeSystemCached는 캐시 오류를
// Warning으로 삼키므로 처리기가 컴파일 뒤 required 설정으로 판단한다 — 너겟 R-1). 메모리 부족만
// Find·Store가 실패로 돌려준다(이때도 FirstError에 남긴다).
//
// 사용 예:
//   PlumeNuggetCompileCache cache(allocator, *context.nuggets, PlumeSystemCookProcessorId, false);
//   auto compiled = CompilePlumeSystemCached(inputs.Request(), cache);
//   if (cache.Mismatched()) { /* NuggetMismatch */ }
//
// 수명: nuggets보다 먼저 없앤다. 스레드: 한 쿠킹 호출 안에서만 쓴다.
namespace rocks {

class ROCKS_PLUMECOOK_API PlumeNuggetCompileCache final : public PlumeCompileCache {
public:
    PlumeNuggetCompileCache(Allocator& allocator, NuggetCache& nuggets,
                            const NuggetProcessorId& processor, bool verify) noexcept;

    Result<Optional<PlumeCompileCacheEntry>> Find(const ContentHash& key) noexcept override;
    Result<void> Store(const ContentHash& key,
                       const PlumeCompileCacheEntry& entry) noexcept override;

    // 첫 너겟 실패 오류다(없으면 None).
    ErrorCode FirstError() const noexcept {
        return firstError_;
    }

    // 대조에서 같은 키에 다른 값이 있었는가다.
    bool Mismatched() const noexcept {
        return mismatched_;
    }

    // 값을 돌려준 적중 수다(시험 — 값이 빠진 원소는 세지 않는다).
    uint32 Hits() const noexcept {
        return hits_;
    }

private:
    Result<ContentHash> NuggetKeyOf(const ContentHash& key) const noexcept;
    void Note(ErrorCode error) noexcept;

    Allocator* allocator_;
    NuggetCache* nuggets_;
    NuggetProcessorId processor_;
    bool verify_ = false;
    ErrorCode firstError_ = ErrorCode::None;
    bool mismatched_ = false;
    uint32 hits_ = 0;
    // 마지막 적중의 컴파일 키와 Record digest다(같은 키 Store 앞 Reject).
    bool hasHit_ = false;
    ContentHash hitKey_{};
    ContentHash hitDigest_{};
};

} // namespace rocks
