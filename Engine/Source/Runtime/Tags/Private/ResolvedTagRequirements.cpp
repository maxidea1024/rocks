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

    query_.expressions.Clear();
    query_.tags.Clear();
    if (auto copied = query_.expressions.TryAppend(source.query.expressions.View()); !copied) {
        return Result<uint32>::Failure(copied.Error());
    }

    if (auto copied = query_.tags.TryAppend(source.query.tags.View()); !copied) {
        return Result<uint32>::Failure(copied.Error());
    }

    return Result<uint32>::Success(unknown);
}

bool ResolvedTagRequirements::Matches(const TagIdSet& tags) const noexcept {
    return tags.HasAll(required_) && !tags.HasAny(ignored_) &&
           (query_.IsEmpty() || MatchesQuery(query_, tags));
}

} // namespace rocks::tags
