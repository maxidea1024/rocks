#include "TagCountMap.h"

#include <Base/NumericLimits.h>
#include <Core/Assert.h>

namespace rocks::detail {

TagCountMap::TagCountMap(const tags::TagDictionary& dictionary, Allocator& allocator) noexcept
    : owned_(dictionary, allocator), entries_(allocator) {
}

uint32 TagCountMap::Entry::* TagCountMap::GrantField(TagGrant grant) noexcept {
    switch (grant) {
    case TagGrant::Loose:
        return &Entry::loose;
    case TagGrant::Effect:
        return &Entry::effect;
    case TagGrant::Ability:
        break;
    }

    return &Entry::ability;
}

void TagCountMap::CheckTag(tags::TagId tag) const noexcept {
    ROCKS_ASSERT(Dictionary().Contains(tag));
}

void TagCountMap::MarkPending(tags::TagId tag, Entry& entry) noexcept {
    if (entry.pending) {
        return;
    }

    entry.pending = true;
    entry.nextPending = 0;
    if (lastPending_ == 0) {
        firstPending_ = tag.value;
    } else {
        entries_.Find(lastPending_)->nextPending = tag.value;
    }

    lastPending_ = tag.value;
}

Result<void> TagCountMap::TryAdd(tags::TagId tag, TagGrant grant, uint32 count) noexcept {
    CheckTag(tag);
    if (count == 0) {
        return Result<void>::Success();
    }

    // 실패할 수 있는 일을 먼저 한다. 수가 0인 칸이 남는 것은 괜찮다.
    for (tags::TagId at = tag; at.IsValid(); at = Dictionary().Parent(at)) {
        auto entry = entries_.FindOrAdd(at.value);
        if (!entry) {
            return Result<void>::Failure(entry.Error());
        }

        if (entry.Value().value->total > NumericLimits<uint32>::Max() - count) {
            return Result<void>::Failure(ErrorCode::Overflow);
        }
    }

    if (auto added = owned_.TryAdd(tag); !added) {
        return Result<void>::Failure(added.Error());
    } else if (added.Value()) {
        ++revision_;
    }

    ++countRevision_;
    entries_.Find(tag.value)->*GrantField(grant) += count;
    for (tags::TagId at = tag; at.IsValid(); at = Dictionary().Parent(at)) {
        Entry& entry = *entries_.Find(at.value);
        entry.total += count;
        MarkPending(at, entry);
    }

    return Result<void>::Success();
}

uint32 TagCountMap::Remove(tags::TagId tag, TagGrant grant, uint32 count) noexcept {
    CheckTag(tag);
    Entry* const own = entries_.Find(tag.value);
    if (own == nullptr) {
        return 0;
    }

    uint32& granted = own->*GrantField(grant);
    const uint32 removed = granted < count ? granted : count;
    if (removed == 0) {
        return 0;
    }

    ++countRevision_;
    granted -= removed;
    if (own->loose == 0 && own->effect == 0 && own->ability == 0) {
        (void)owned_.Remove(tag);
        ++revision_;
    }

    for (tags::TagId at = tag; at.IsValid(); at = Dictionary().Parent(at)) {
        Entry& entry = *entries_.Find(at.value);
        entry.total -= removed;
        MarkPending(at, entry);
    }

    return removed;
}

uint32 TagCountMap::Count(tags::TagId tag) const noexcept {
    CheckTag(tag);
    const Entry* const entry = entries_.Find(tag.value);
    return entry != nullptr ? entry->total : 0;
}

uint32 TagCountMap::ReportedCount(tags::TagId tag) const noexcept {
    CheckTag(tag);
    const Entry* const entry = entries_.Find(tag.value);
    return entry != nullptr ? entry->reported : 0;
}

uint32 TagCountMap::GrantedCount(tags::TagId tag, TagGrant grant) const noexcept {
    CheckTag(tag);
    const Entry* const entry = entries_.Find(tag.value);
    return entry != nullptr ? entry->*GrantField(grant) : 0;
}

Optional<TagCountChange> TagCountMap::PopChange() noexcept {
    while (firstPending_ != 0) {
        const tags::TagId tag{firstPending_};
        Entry& entry = *entries_.Find(tag.value);
        firstPending_ = entry.nextPending;
        if (firstPending_ == 0) {
            lastPending_ = 0;
        }

        entry.pending = false;
        entry.nextPending = 0;
        const TagCountChange change{tag, entry.reported, entry.total};
        if (change.old != change.now) {
            entry.reported = entry.total;
            return change;
        }
    }

    return {};
}

bool TagCountMap::DropChanges() noexcept {
    bool dropped = false;
    while (PopChange().HasValue()) {
        dropped = true;
    }

    return dropped;
}

} // namespace rocks::detail
