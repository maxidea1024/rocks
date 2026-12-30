#include <Tags/ResolvedTagRequirements.h>
#include <Tags/TagRequirements.h>
#include <Tags/TagValues.h>

namespace rocks::tags {

Result<uint32> ResolvedTagRequirements::Read(const TagRequirements& source) noexcept {
    if (!IsWellFormed(source.query)) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    const TagDictionary& dictionary = required_.Dictionary();
    auto required = TryToTagIdSet(dictionary, source.required, required_);
    if (!required) {
        return required;
    }

    auto ignored = TryToTagIdSet(dictionary, source.ignored, ignored_);
    if (!ignored) {
        return ignored;
    }

    uint32 unknown = required.Value() + ignored.Value();
    for (const Tag& tag : source.query.tags) {
        unknown += Resolve(dictionary, tag).IsValid() ? 0u : 1u;
    }

    if (auto copied = CopyQuery(source.query); !copied) {
        return Result<uint32>::Failure(copied.Error());
    }

    return Result<uint32>::Success(unknown);
}

Result<void> ResolvedTagRequirements::TryCopyFrom(const ResolvedTagRequirements& source) noexcept {
    if (&source == this) {
        return Result<void>::Success();
    }

    if (auto copied = required_.TryCopyFrom(source.required_); !copied) {
        return copied;
    }

    if (auto copied = ignored_.TryCopyFrom(source.ignored_); !copied) {
        return copied;
    }

    return CopyQuery(source.query_);
}

Result<void> ResolvedTagRequirements::CopyQuery(const TagQuery& source) noexcept {
    query_.expressions.Clear();
    query_.tags.Clear();
    if (auto copied = query_.expressions.TryAppend(source.expressions.View()); !copied) {
        return copied;
    }

    return query_.tags.TryAppend(source.tags.View());
}

bool ResolvedTagRequirements::Matches(const TagIdSet& tags) const noexcept {
    return tags.HasAll(required_) && !tags.HasAny(ignored_) &&
           (query_.IsEmpty() || MatchesQuery(query_, tags));
}

} // namespace rocks::tags
