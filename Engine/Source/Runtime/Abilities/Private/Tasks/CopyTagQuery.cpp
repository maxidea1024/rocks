#include "CopyTagQuery.h"

#include <Tags/TagDictionary.h>
#include <Tags/TagValues.h>

namespace rocks::detail {

Result<void> CopyTagQuery(const tags::TagQuery& source, const tags::TagDictionary& dictionary,
                          tags::TagQuery& query, Array<tags::TagId>& tags) noexcept {
    if (source.IsEmpty() || !tags::IsWellFormed(source)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto copied = query.expressions.TryAppend(source.expressions.View()); !copied) {
        return copied;
    }

    if (auto copied = query.tags.TryAppend(source.tags.View()); !copied) {
        return copied;
    }

    for (const tags::Tag& tag : query.tags) {
        const tags::TagId id = tags::Resolve(dictionary, tag);
        if (!id.IsValid()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto added = tags.TryPushBack(id); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::detail
