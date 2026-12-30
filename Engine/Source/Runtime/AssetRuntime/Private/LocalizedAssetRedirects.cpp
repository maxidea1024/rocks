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

bool RedirectEntryBefore(const CookedManifestEntry& entry, AssetId source) noexcept {
    return GuidLess(entry.asset.value, source.value);
}

// 요청 언어를 확인한다. pseudo 언어는 CLDR 표에 없어 사슬을 짓지 않는다(원본 에셋을 보인다).
Result<void> CheckRedirectCulture(const CultureTag& culture) noexcept {
    if (IsPseudoCulture(culture)) {
        return Result<void>::Success();
    }

    auto chain = BuildCultureChain(culture);
    return chain ? Result<void>::Success() : Result<void>::Failure(chain.Error());
}

// source가 쓸 언어다: 대표 타입이 typeCultures에 있으면 그 언어, 아니면 requested다. source가
// entries에 없으면 CorruptData다. 반환 포인터는 인자 안을 가리킨다.
Result<const CultureTag*> RedirectCultureOf(AssetId source, const CultureTag& requested,
                                            Span<const AssetTypeCulture> typeCultures,
                                            Span<const CookedManifestEntry> entries) noexcept {
    if (typeCultures.IsEmpty()) {
        return Result<const CultureTag*>::Success(&requested);
    }

    const usize at = algo::LowerBound(entries, source, RedirectEntryBefore);
    if (at == entries.Size() || !(entries[at].asset == source)) {
        return Result<const CultureTag*>::Failure(ErrorCode::CorruptData);
    }

    for (const AssetTypeCulture& row : typeCultures) {
        if (row.type == entries[at].type) {
            return Result<const CultureTag*>::Success(&row.culture);
        }
    }

    return Result<const CultureTag*>::Success(&requested);
}

} // namespace

LocalizedAssetRedirects::LocalizedAssetRedirects(Allocator& allocator) noexcept
    : allocator_(&allocator), entries_(allocator) {
}

Result<void> LocalizedAssetRedirects::Build(Span<const CookedManifestLocalizedVariant> pairs,
                                            const CultureTag& requested) noexcept {
    return Build(pairs, requested, {}, {});
}

Result<void> LocalizedAssetRedirects::Build(Span<const CookedManifestLocalizedVariant> pairs,
                                            const CultureTag& requested,
                                            Span<const AssetTypeCulture> typeCultures,
                                            Span<const CookedManifestEntry> entries) noexcept {
    // 요청을 먼저 확인한다(짝이 없어도 같은 오류 — 결과가 pairs에 따라 달라지지 않게).
    if (auto checked = CheckRedirectCulture(requested); !checked) {
        return checked;
    }

    for (usize index = 0; index < typeCultures.Size(); ++index) {
        if (auto checked = CheckRedirectCulture(typeCultures[index].culture); !checked) {
            return checked;
        }

        for (usize earlier = 0; earlier < index; ++earlier) {
            if (typeCultures[earlier].type == typeCultures[index].type) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }
    }

    Array<LocalizedAssetRedirect> built(*allocator_);
    if (IsPseudoCulture(requested) && typeCultures.IsEmpty()) {
        entries_ = Move(built);
        return Result<void>::Success();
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

        auto culture = RedirectCultureOf(source, requested, typeCultures, entries);
        if (!culture) {
            return Result<void>::Failure(culture.Error());
        }

        if (IsPseudoCulture(*culture.Value())) {
            first = end;
            continue;
        }

        // 요청과 행 언어를 이미 확인했으므로 남는 오류는 고른 폴더 상한(CapacityExceeded)과 긴 폴더
        // 태그의 확장 상한이다.
        auto order = SelectCultureFolders(*culture.Value(), folders.View());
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
