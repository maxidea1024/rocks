#include "MaterialNameList.h"

#include <Core/Move.h>

namespace rocks::editor {

namespace {

// 설정 값 표기에서 목록의 원소를 가른다. 이름에는 없는 글자다.
constexpr StringView MaterialNameSeparator = ",";

Result<void> PushMaterialName(StringView name, Array<String>& out) noexcept {
    String copy(out.GetAllocator());
    if (auto copied = copy.TryAssign(name); !copied) {
        return copied;
    }

    return out.TryPushBack(Move(copy));
}

} // namespace

bool ContainsMaterialName(Span<const String> names, StringView name) noexcept {
    for (const String& listed : names) {
        if (listed.View() == name) {
            return true;
        }
    }

    return false;
}

Result<void> CopyMaterialNames(Span<const String> names, Array<String>& out) noexcept {
    out.Clear();
    for (const String& name : names) {
        if (auto copied = PushMaterialName(name.View(), out); !copied) {
            out.Clear();
            return copied;
        }
    }

    return Result<void>::Success();
}

Result<void> ToggleMaterialName(Span<const String> names, StringView name, bool isListed,
                                Array<String>& next, StringBuilderBase& text) noexcept {
    for (const String& listed : names) {
        if (listed.View() == name) {
            continue;
        }

        if (auto copied = PushMaterialName(listed.View(), next); !copied) {
            return copied;
        }
    }

    if (isListed) {
        if (auto added = PushMaterialName(name, next); !added) {
            return added;
        }
    }

    for (usize index = 0; index < next.Size(); ++index) {
        if (index > 0) {
            if (auto separated = text.TryAppend(MaterialNameSeparator); !separated) {
                return separated;
            }
        }

        if (auto written = text.TryAppend(next[index].View()); !written) {
            return written;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
