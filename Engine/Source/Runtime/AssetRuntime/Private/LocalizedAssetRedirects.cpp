#include <AssetRuntime/LocalizedAssetRedirects.h>

#include <AssetRuntime/LocalizedAssetCulture.h>
#include <Core/Algorithms.h>
#include <Localization/CultureTag.h>

// 언어별 에셋 판의 실행 중 해석 표다(Docs/Design/Localization 6.5절 "LZ5d3 구현 규칙").
namespace rocks {

namespace {

bool RedirectBefore(const LocalizedAssetRedirect& redirect, AssetId source) noexcept {
    return GuidLess(redirect.source.value, source.value);
}

} // namespace

LocalizedAssetRedirects::LocalizedAssetRedirects(Allocator& allocator) noexcept
    : allocator_(&allocator), entries_(allocator) {
}

Result<void> LocalizedAssetRedirects::Build(Span<const CookedManifestLocalizedVariant> pairs,
                                            const CultureTag& requested) noexcept {
    Array<LocalizedAssetRedirect> built(*allocator_);
    // pseudo 언어는 CLDR 표에 없어 사슬을 짓지 않는다 — 원본 에셋을 보인다.
    if (IsPseudoCulture(requested)) {
        entries_ = Move(built);
        return Result<void>::Success();
    }

    // 요청을 먼저 확인한다(짝이 없어도 같은 오류 — 결과가 pairs에 따라 달라지지 않게).
    if (auto chain = BuildCultureChain(requested); !chain) {
        return Result<void>::Failure(chain.Error());
    }

    Array<CultureTag> folders(*allocator_);
    usize first = 0;
    while (first < pairs.Size()) {
        const AssetId source = pairs[first].source;
        if (first > 0 && !GuidLess(pairs[first - 1].source.value, source.value)) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        folders.Clear();
        usize end = first;
        for (; end < pairs.Size() && pairs[end].source == source; ++end) {
            const StringView culture = pairs[end].culture.View();
            if (end > first &&
                StringView::CompareBytes(pairs[end - 1].culture.View(), culture) >= 0) {
                return Result<void>::Failure(ErrorCode::CorruptData);
            }

            // 매니페스트 검증(LZ5d2a)과 같은 판정이다 — 원문 언어·pseudo·모르는 언어 행도 손상이다.
            auto tag = CultureTag::Parse(culture);
            if (CheckLocalizedAssetCulture(culture) != LocalizedCultureFolder::Valid || !tag) {
                return Result<void>::Failure(ErrorCode::CorruptData);
            }

            if (auto pushed = folders.TryPushBack(tag.Value()); !pushed) {
                return pushed;
            }
        }

        // 요청과 행 언어를 이미 확인했으므로 남는 오류는 고른 폴더 상한(CapacityExceeded)과 긴 폴더
        // 태그의 확장 상한이다.
        auto order = SelectCultureFolders(requested, folders.View());
        if (!order) {
            return Result<void>::Failure(order.Error());
        }

        if (order.Value().count > 0) {
            const usize chosen = first + order.Value().folders[0];
            if (auto pushed =
                    built.TryPushBack(LocalizedAssetRedirect{source, pairs[chosen].variant});
                !pushed) {
                return pushed;
            }
        }

        first = end;
    }

    entries_ = Move(built);
    return Result<void>::Success();
}

void LocalizedAssetRedirects::Clear() noexcept {
    entries_.Clear();
}

AssetId LocalizedAssetRedirects::Resolve(AssetId source) const noexcept {
    const usize at = algo::LowerBound(entries_.View(), source, RedirectBefore);
    if (at < entries_.Size() && entries_[at].source == source) {
        return entries_[at].variant;
    }

    return source;
}

} // namespace rocks
