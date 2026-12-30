#pragma once

#include <Core/Text/StringView.h>

namespace rocks::retarget_detail {

// path가 field이거나 그 안의 칸인지다. 예: settings.offset.x는 settings.offset 안이다.
inline bool IsInField(StringView path, StringView field) noexcept {
    return path == field ||
           (path.StartsWith(field, StringComparison::CaseSensitive) &&
            path.SliceBytes(field.ByteCount(), path.ByteCount() - field.ByteCount())
                .StartsWith(".", StringComparison::CaseSensitive));
}

} // namespace rocks::retarget_detail
