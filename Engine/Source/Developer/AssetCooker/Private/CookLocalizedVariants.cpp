#include <AssetCooker/CookLocalizedVariants.h>

#include <AssetDatabase/LocalizedAssetPath.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Algorithms.h>

namespace rocks {

namespace {

// 경로 힌트를 읽은 항목 하나다(경로와 그 항목 번호).
struct CookHintedEntry {
    LogicalPath path;
    usize entry = 0;
};

// 행 순서다(원본 GuidLess, 언어 byte — 쓰기 검증 LocalizedVariantOrder와 같다).
bool CookLocalizedRowLess(const CookedManifestLocalizedVariant& left,
                          const CookedManifestLocalizedVariant& right) noexcept {
    if (!(left.source == right.source)) {
        return GuidLess(left.source.value, right.source.value);
    }

    return StringView::CompareBytes(left.culture.View(), right.culture.View()) < 0;
}

// key와 비교 키가 같은 항목이 하나뿐이면 그 hinted 번호, 아니면(없음·둘 이상) 거짓이다. sorted는
// 비교 키 순 hinted 번호다.
bool CookHintUnique(const Array<CookHintedEntry>& hinted, const Array<usize>& sorted,
                    StringView key, usize& found) noexcept {
    const usize at =
        algo::LowerBound(sorted.View(), key, [&hinted](usize index, StringView wanted) noexcept {
            return StringView::CompareBytes(hinted[index].path.Key(), wanted) < 0;
        });
    if (at >= sorted.Size() || hinted[sorted[at]].path.Key() != key) {
        return false;
    }

    if (at + 1 < sorted.Size() && hinted[sorted[at + 1]].path.Key() == key) {
        return false;
    }

    found = sorted[at];
    return true;
}

Result<void> FillCookLocalizedRows(Allocator& allocator, CookedManifest& manifest) noexcept {
    Array<CookHintedEntry> hinted(allocator);
    for (usize index = 0; index < manifest.entries.Size(); ++index) {
        auto path = ParseLogicalPath(allocator, manifest.entries[index].pathHint.View(), nullptr);
        if (!path) {
            // 논리 경로가 아닌 힌트는 짝을 짓지 않는다(할당 실패만 오류다).
            if (path.Error() == ErrorCode::InvalidArgument) {
                continue;
            }

            return Result<void>::Failure(path.Error());
        }

        if (auto pushed = hinted.TryPushBack(CookHintedEntry{Move(path.Value()), index}); !pushed) {
            return pushed;
        }
    }

    Array<usize> sorted(allocator);
    if (auto sized = sorted.TryReserve(hinted.Size()); !sized) {
        return sized;
    }

    for (usize index = 0; index < hinted.Size(); ++index) {
        (void)sorted.TryPushBack(index);
    }

    algo::Sort(sorted.View(), [&hinted](usize left, usize right) noexcept {
        return StringView::CompareBytes(hinted[left].path.Key(), hinted[right].path.Key()) < 0;
    });

    for (const CookHintedEntry& variant : hinted) {
        const LocalizedAssetPathParts parts = SplitLocalizedAssetPath(variant.path);
        if (parts.kind != LocalizedAssetPathKind::Variant ||
            CheckLocalizedAssetCulture(parts.culture) != LocalizedCultureFolder::Valid) {
            continue;
        }

        // 판 자신의 비교 키가 겹치면(같은 경로 둘) 짝을 짓지 않는다.
        usize self = 0;
        if (!CookHintUnique(hinted, sorted, variant.path.Key(), self)) {
            continue;
        }

        auto sourcePath = LocalizedAssetSourcePath(allocator, variant.path);
        if (!sourcePath) {
            return Result<void>::Failure(sourcePath.Error());
        }

        usize source = 0;
        if (!CookHintUnique(hinted, sorted, sourcePath.Value().Key(), source)) {
            continue;
        }

        auto row = manifest.localizedVariants.TryEmplaceBack(allocator);
        if (!row) {
            return Result<void>::Failure(row.Error());
        }

        CookedManifestLocalizedVariant& added = *row.Value();
        added.source = manifest.entries[hinted[source].entry].asset;
        added.variant = manifest.entries[variant.entry].asset;
        if (auto assigned = added.culture.TryAssign(parts.culture); !assigned) {
            return assigned;
        }
    }

    algo::Sort(manifest.localizedVariants.View(), CookLocalizedRowLess);
    return Result<void>::Success();
}

} // namespace

Result<void> FillCookedLocalizedVariants(Allocator& allocator, CookedManifest& manifest) noexcept {
    manifest.localizedVariants.Clear();
    auto filled = FillCookLocalizedRows(allocator, manifest);
    if (!filled) {
        manifest.localizedVariants.Clear();
    }

    return filled;
}

} // namespace rocks
