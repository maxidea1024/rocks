#include <Core/Move.h>
#include <PlantGraphTools/Graph/PlantValueCache.h>

// 지문으로 찾는 계산 결과다(Docs/Design/Foliage 15.5절).
namespace rocks::plant {

PlantValueCache::PlantValueCache(Allocator& allocator, usize maxBytes) noexcept
    : allocator_(allocator), entries_(allocator), maxBytes_(maxBytes) {
}

const PlantValueCache::Entry* PlantValueCache::Find(const ContentHash& fingerprint) noexcept {
    for (Entry& entry : entries_) {
        if (entry.fingerprint == fingerprint) {
            entry.lastUse = ++uses_;
            return &entry;
        }
    }

    return nullptr;
}

void PlantValueCache::Store(const ContentHash& fingerprint, const PlantValue& value,
                            Span<const PlantGraphProblem> warnings) noexcept {
    const usize size = value.ByteSize();
    if (size > maxBytes_) {
        return;
    }

    Entry entry(allocator_);
    entry.fingerprint = fingerprint;
    entry.value = value;
    entry.bytes = size;
    entry.lastUse = ++uses_;
    if (!entry.warnings.TryAppend(warnings)) {
        return;
    }

    while (!entries_.IsEmpty() && (bytes_ > maxBytes_ - size || entries_.Size() >= MaxEntries)) {
        RemoveOldest();
    }

    if (entries_.TryPushBack(Move(entry))) {
        bytes_ += size;
    }
}

void PlantValueCache::RemoveOldest() noexcept {
    usize oldest = 0;
    for (usize index = 1; index < entries_.Size(); ++index) {
        if (entries_[index].lastUse < entries_[oldest].lastUse) {
            oldest = index;
        }
    }

    bytes_ -= entries_[oldest].bytes;
    (void)entries_.TryRemoveAt(oldest);
}

void PlantValueCache::Clear() noexcept {
    entries_.Clear();
    bytes_ = 0;
}

} // namespace rocks::plant
