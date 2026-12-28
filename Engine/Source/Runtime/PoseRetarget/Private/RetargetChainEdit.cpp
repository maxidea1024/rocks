#include "RetargetNames.h"

#include <Core/Text/NamePool.h>
#include <PoseRetarget/RetargetChainEdit.h>

namespace rocks {

Result<Name> RetargetChainEdit::Intern(StringView text) const noexcept {
    return fill_.names != nullptr ? fill_.names->TryIntern(text)
                                  : Result<Name>::Failure(ErrorCode::NotReady);
}

bool RetargetChainEdit::HasName(Span<const Name> names, Name name) noexcept {
    return retarget_detail::HasName(names, name);
}

Span<const Name> RetargetChainEdit::Wanted(RetargetChainRows rows) const noexcept {
    switch (rows) {
    case RetargetChainRows::All:
        return fill_.all;
    case RetargetChainRows::WithGoal:
        return fill_.withGoal;
    case RetargetChainRows::MappedWithGoal:
        break;
    }

    return fill_.mappedWithGoal;
}

} // namespace rocks
