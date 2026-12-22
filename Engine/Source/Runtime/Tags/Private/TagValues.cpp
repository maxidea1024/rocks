#include <Tags/TagValues.h>

#include <Platform/Fatal.h>

namespace rocks::tags {

TagId Resolve(const TagDictionary& dictionary, const Tag& tag) noexcept {
    return dictionary.FindById(tag.id);
}

Tag FromTagId(const TagDictionary& dictionary, TagId tag) noexcept {
    Tag value;
    if (tag.IsValid()) {
        value.id = dictionary.IdOf(tag);
    }

    return value;
}

Result<uint32> TryToTagIdSet(const TagDictionary& dictionary, const TagSet& tags,
                             TagIdSet& out) noexcept {
    if (&out.Dictionary() != &dictionary) {
        platform::Fatal("TryToTagIdSet: the output set uses a different tag dictionary");
    }

    out.Clear();
    uint32 unknown = 0;
    for (const Tag& tag : tags.tags) {
        const TagId resolved = dictionary.FindById(tag.id);
        if (!resolved.IsValid()) {
            ++unknown;
            continue;
        }

        if (auto added = out.TryAdd(resolved); !added) {
            return Result<uint32>::Failure(added.Error());
        }
    }

    return Result<uint32>::Success(unknown);
}

Result<void> TryFromTagIdSet(const TagIdSet& set, TagSet& out) noexcept {
    out.tags.Clear();
    if (auto reserved = out.tags.TryReserve(set.Count()); !reserved) {
        return reserved;
    }

    for (const TagId tag : set.Tags()) {
        if (auto pushed = out.tags.TryPushBack(FromTagId(set.Dictionary(), tag)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

bool HasTag(const TagDictionary& dictionary, const TagSet& tags, TagId tag) noexcept {
    if (!tag.IsValid()) {
        return false;
    }

    for (const Tag& value : tags.tags) {
        if (dictionary.Matches(dictionary.FindById(value.id), tag)) {
            return true;
        }
    }

    return false;
}

bool HasTagExact(const TagDictionary& dictionary, const TagSet& tags, TagId tag) noexcept {
    if (!tag.IsValid()) {
        return false;
    }

    const Guid id = dictionary.IdOf(tag);
    for (const Tag& value : tags.tags) {
        if (value.id == id) {
            return true;
        }
    }

    return false;
}

bool HasAnyTag(const TagDictionary& dictionary, const TagSet& tags, const TagSet& other,
               bool exact) noexcept {
    for (const Tag& value : other.tags) {
        const TagId tag = Resolve(dictionary, value);
        if (exact ? HasTagExact(dictionary, tags, tag) : HasTag(dictionary, tags, tag)) {
            return true;
        }
    }

    return false;
}

bool HasAllTags(const TagDictionary& dictionary, const TagSet& tags, const TagSet& other,
                bool exact) noexcept {
    for (const Tag& value : other.tags) {
        const TagId tag = Resolve(dictionary, value);
        if (!(exact ? HasTagExact(dictionary, tags, tag) : HasTag(dictionary, tags, tag))) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::tags
