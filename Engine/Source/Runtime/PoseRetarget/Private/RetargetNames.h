#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/Name.h>

namespace rocks::retarget_detail {

inline bool HasName(Span<const Name> names, Name name) noexcept {
    for (const Name one : names) {
        if (one == name) {
            return true;
        }
    }

    return false;
}

} // namespace rocks::retarget_detail
