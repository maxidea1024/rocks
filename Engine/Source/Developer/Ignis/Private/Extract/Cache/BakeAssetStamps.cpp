#include "BakeAssetStamps.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>

namespace rocks::bake_extract {

namespace BakeAssetStamps_cpp {

namespace {

using bake_validity::AssetStamp;

bool IsMissing(const AssetStamp& stamp) noexcept {
    return stamp.kind == AssetStamp::Kind::Missing;
}

bool IsDerived(const EditorPackageSet& packages, AssetId asset) noexcept {
    if (const EditorPackageInfo* info = packages.Find(asset)) {
        return info->derived;
    }

    const AssetIndex* index = packages.Index();
    if (index == nullptr) {
        return false;
    }

    auto entry = index->FindById(asset);
    return entry && entry.Value()->derived;
}

} // namespace

} // namespace BakeAssetStamps_cpp

bool BakeAssetStamps::IsSame(const EditorPackageSet& packages, AssetId asset,
                             const Entry& entry) noexcept {
    using namespace BakeAssetStamps_cpp;
    if (entry.isTorn) {
        return false;
    }

    const AssetStamp now = bake_validity::ReadAssetStamp(packages, asset);
    return entry.isContentRead ? now == entry.stamp : IsMissing(now) == IsMissing(entry.stamp);
}

Result<void> BakeAssetStamps::Begin(const EditorPackageSet& packages,
                                    AssetChanges& changes) noexcept {
    using namespace BakeAssetStamps_cpp;
    ErrorCode error = ErrorCode::None;
    entries_.ForEach([&](const AssetId& asset, const Entry& entry) noexcept {
        const bool isKnown = !(entry.isContentRead && entry.isDerived);
        if (error != ErrorCode::None || (isKnown && IsSame(packages, asset, entry))) {
            return;
        }

        const bool isGone = IsMissing(bake_validity::ReadAssetStamp(packages, asset));
        const AssetChange change = isGone ? AssetChange::Vanished : AssetChange::Content;
        if (auto added = changes.Insert(asset, change); !added) {
            error = added.Error();
        }
    });
    if (error != ErrorCode::None) {
        return Result<void>::Failure(error);
    }

    // 간직한 것이 아직 가리킬 수 있어 지우지 않는다. 이제 사라지거나 다시 생기는지만 본다.
    changes.ForEach([&](const AssetId& asset, const AssetChange&) noexcept {
        Entry& entry = *entries_.Find(asset);
        entry = Entry{};
        entry.stamp = bake_validity::ReadAssetStamp(packages, asset);
    });
    ++round_;
    return Result<void>::Success();
}

Result<void> BakeAssetStamps::NoteContent(const EditorPackageSet& packages,
                                          AssetId asset) noexcept {
    using namespace BakeAssetStamps_cpp;
    const AssetStamp stamp = bake_validity::ReadAssetStamp(packages, asset);
    auto found = entries_.FindOrAdd(asset);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    Entry& entry = *found.Value().value;
    const bool isFirst = found.Value().outcome == InsertOutcome::Inserted;
    if (!isFirst && !IsSame(packages, asset, entry)) {
        // 다음 추출이 앞의 것을 읽은 것도 버려야 한다.
        entry.isTorn = true;
    } else if (!entry.isContentRead) {
        entry.stamp = stamp;
    }

    entry.isContentRead = true;
    entry.isDerived = IsDerived(packages, asset);
    entry.round = round_;
    return Result<void>::Success();
}

Result<void> BakeAssetStamps::NoteReference(const EditorPackageSet& packages,
                                            AssetId asset) noexcept {
    auto found = entries_.FindOrAdd(asset);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    Entry& entry = *found.Value().value;
    if (found.Value().outcome == InsertOutcome::Inserted) {
        entry.stamp = bake_validity::ReadAssetStamp(packages, asset);
    } else if (!entry.isContentRead && !IsSame(packages, asset, entry)) {
        entry.isTorn = true;
    }

    if (!entry.isContentRead) {
        entry.round = round_;
    }

    return Result<void>::Success();
}

bool BakeAssetStamps::IsCurrent(const EditorPackageSet& packages,
                                Span<const AssetId> used) const noexcept {
    for (const AssetId& asset : used) {
        const Entry* entry = entries_.Find(asset);
        if (entry == nullptr || !IsSame(packages, asset, *entry)) {
            return false;
        }
    }

    bool isCurrent = true;
    entries_.ForEach([&](const AssetId& asset, const Entry& entry) noexcept {
        isCurrent = isCurrent && (entry.round != round_ || IsSame(packages, asset, entry));
    });
    return isCurrent;
}

} // namespace rocks::bake_extract
