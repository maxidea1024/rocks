#include <SkeletonView/PoolNames.h>

#include <Core/Move.h>
#include <Core/Text/NamePool.h>

namespace rocks::editor {

Result<Name> FindNameIn(NamePool& from, Name name, NamePool& to) noexcept {
    if (&from == &to || name.IsNone()) {
        return Result<Name>::Success(name);
    }

    const auto text = from.Acquire(name);
    if (!text) {
        return Result<Name>::Failure(text.Error());
    }

    auto known = to.TryFind(text.Value().View());
    return !known && known.Error() == ErrorCode::NotFound ? Result<Name>::Success(Name{})
                                                          : Move(known);
}

} // namespace rocks::editor
