#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Optional.h>
#include <Core/Text/Name.h>

namespace rocks::editor {

// "None" 뒤에 names를 놓은 고르는 칸에서 name의 자리다. None이면 0이고, 목록에 없는 이름이면 비어
// 있다.
//
// 사용 예:
//   const Optional<uint32> choice = PlaceOfName(section.nextSection, sectionNames.View());
inline Optional<uint32> PlaceOfName(Name name, Span<const Name> names) noexcept {
    if (name.IsNone()) {
        return Optional<uint32>(0);
    }

    for (uint32 index = 0; index < names.Size(); ++index) {
        if (names[index] == name) {
            return Optional<uint32>(index + 1);
        }
    }

    return {};
}

} // namespace rocks::editor
