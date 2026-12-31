#include "BakeAssetStamps.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Math/MathUtility.h>

namespace rocks::bake_extract {

namespace BakeAssetStamps_cpp {

namespace {

using bake_validity::AssetStamp;

bool IsMissing(const AssetStamp& stamp) noexcept {
    return stamp.kind == AssetStamp::Kind::Missing;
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
    entry.isDerived = bake_validity::IsDerivedAsset(packages, asset);
    entry.round = round_;
    // 파생 에셋의 판은 원본을 고쳐도 그대로다. 아래에서 entry의 자리가 바뀔 수 있다.
    const AssetId source =
        entry.isDerived ? bake_validity::DerivedAssetSource(packages, asset) : AssetId{};
    return source.IsNull() ? Result<void>::Success() : NoteContent(packages, source);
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

Optional<bake_validity::AssetContentStamp>
BakeAssetStamps::FindContent(const EditorPackageSet& packages, AssetId asset) const noexcept {
    const Entry* entry = entries_.Find(asset);
    if (entry == nullptr || !entry->isContentRead || entry->isTorn) {
        return {};
    }

    bake_validity::AssetContentStamp stamp;
    stamp.asset = entry->stamp;
    if (!entry->isDerived) {
        return stamp;
    }

    stamp.source = bake_validity::DerivedAssetSource(packages, asset);
    const Entry* source = entries_.Find(stamp.source);
    if (source == nullptr || !source->isContentRead || source->isTorn) {
        return {};
    }

    stamp.sourceStamp = source->stamp;
    return stamp;
}

Result<void> BakeAssetStamps::Watch(Span<const AssetId> used) noexcept {
    watched_.Clear();
    next_ = 0;
    left_ = 0;
    Result<void> listed = watched_.TryAppend(used);
    entries_.ForEach([&](const AssetId& asset, const Entry& entry) noexcept {
        if (listed && entry.round == round_) {
            listed = watched_.TryPushBack(asset);
        }
    });
    return listed;
}

bool BakeAssetStamps::FindChange(const EditorPackageSet& packages, usize limit) noexcept {
    const usize count = math::Min(limit, watched_.Size());
    for (usize index = 0; index < count; ++index) {
        const AssetId asset = watched_[next_];
        next_ = (next_ + 1) % watched_.Size();
        left_ -= left_ != 0 ? 1u : 0u;
        const Entry* entry = entries_.Find(asset);
        if (entry == nullptr || !IsSame(packages, asset, *entry)) {
            watched_.Clear();
            next_ = 0;
            left_ = 0;
            return true;
        }
    }

    return false;
}

} // namespace rocks::bake_extract
