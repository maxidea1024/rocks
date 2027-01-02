#include "IndexOrder.h"

#include <Base/Guid.h>
#include <Core/Algorithms.h>

namespace rocks::asset_index_detail {

int CompareIds(AssetId left, AssetId right) noexcept {
    if (left == right) {
        return 0;
    }

    return GuidLess(left.value, right.value) ? -1 : 1;
}

int CompareIndexKey(const AssetIndexEntry& left, const AssetIndexEntry& right) noexcept {
    return StringView::CompareBytes(left.key.View(), right.key.View());
}

int CompareIndexPath(const AssetIndexEntry& left, const AssetIndexEntry& right) noexcept {
    const int key = CompareIndexKey(left, right);
    return key != 0 ? key : StringView::CompareBytes(left.fileName.View(), right.fileName.View());
}

int CompareIndexId(const AssetIndexEntry& left, const AssetIndexEntry& right) noexcept {
    return CompareIds(left.id, right.id);
}

int CompareIndexIdPath(const AssetIndexEntry& left, const AssetIndexEntry& right) noexcept {
    const int id = CompareIndexId(left, right);
    return id != 0 ? id : CompareIndexPath(left, right);
}

int CompareIndexOwnerPath(const AssetIndexEntry& left, const AssetIndexEntry& right) noexcept {
    const int owner = CompareIds(left.importRecord.owner, right.importRecord.owner);
    return owner != 0 ? owner : CompareIndexPath(left, right);
}

bool HasOtherOwner(const AssetIndexEntry& entry) noexcept {
    return entry.importRecord.present && !(entry.importRecord.owner == entry.id);
}

bool IsKeyUnder(StringView key, StringView base) noexcept {
    return key.ByteCount() > base.ByteCount() + 1 &&
           key.StartsWith(base, StringComparison::CaseSensitive) &&
           key.Data()[base.ByteCount()] == '/';
}

Span<AssetIndexEntry* const> EntriesUnder(Span<AssetIndexEntry* const> byPath,
                                          StringView base) noexcept {
    // "<base>/"보다 앞인 키를 건너뛴다.
    const usize low = algo::LowerBound(
        byPath, base, [](const AssetIndexEntry* entry, StringView folder) noexcept {
            const StringView key = entry->key.View();
            if (key.ByteCount() <= folder.ByteCount()) {
                return StringView::CompareBytes(key, folder) <= 0;
            }

            const int head =
                StringView::CompareBytes(StringView(key.Data(), folder.ByteCount()), folder);
            return head != 0 ? head < 0
                             : static_cast<uint8>(key.Data()[folder.ByteCount()]) < uint8{'/'};
        });
    usize high = low;
    while (high < byPath.Size() && IsKeyUnder(byPath[high]->key.View(), base)) {
        ++high;
    }

    return byPath.Slice(low, high - low);
}

Span<AssetIndexEntry* const> EntriesWithKey(Span<AssetIndexEntry* const> byPath,
                                            StringView key) noexcept {
    const usize low =
        algo::LowerBound(byPath, key, [](const AssetIndexEntry* entry, StringView probe) noexcept {
            return StringView::CompareBytes(entry->key.View(), probe) < 0;
        });
    usize high = low;
    while (high < byPath.Size() && byPath[high]->key.View() == key) {
        ++high;
    }

    return byPath.Slice(low, high - low);
}

Span<AssetIndexEntry* const> EntriesWithId(Span<AssetIndexEntry* const> byId, AssetId id) noexcept {
    const usize low =
        algo::LowerBound(byId, id, [](const AssetIndexEntry* entry, AssetId probe) noexcept {
            return CompareIds(entry->id, probe) < 0;
        });
    usize high = low;
    while (high < byId.Size() && byId[high]->id == id) {
        ++high;
    }

    return byId.Slice(low, high - low);
}

} // namespace rocks::asset_index_detail
