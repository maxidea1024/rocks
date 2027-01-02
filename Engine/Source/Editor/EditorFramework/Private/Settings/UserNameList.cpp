#include <Core/Move.h>
#include <EditorFramework/Settings/UserNameList.h>

namespace rocks::editor {

namespace {

// 설정 값 표기에서 목록의 원소를 가른다. 이름에는 없는 글자다.
constexpr StringView UserNameSeparator = ",";

Result<void> PushUserName(StringView name, Array<String>& out) noexcept {
    String copy(out.GetAllocator());
    if (auto copied = copy.TryAssign(name); !copied) {
        return copied;
    }

    return out.TryPushBack(Move(copy));
}

} // namespace

bool ContainsUserName(Span<const String> names, StringView name) noexcept {
    for (const String& listed : names) {
        if (listed.View() == name) {
            return true;
        }
    }

    return false;
}

Result<void> CopyUserNames(Span<const String> names, Array<String>& out) noexcept {
    out.Clear();
    for (const String& name : names) {
        if (auto copied = PushUserName(name.View(), out); !copied) {
            out.Clear();
            return copied;
        }
    }

    return Result<void>::Success();
}

Result<void> JoinUserNames(Span<const String> names, StringBuilderBase& text) noexcept {
    for (usize index = 0; index < names.Size(); ++index) {
        if (index > 0) {
            if (auto separated = text.TryAppend(UserNameSeparator); !separated) {
                return separated;
            }
        }

        if (auto written = text.TryAppend(names[index].View()); !written) {
            return written;
        }
    }

    return Result<void>::Success();
}

Result<void> ToggleUserName(Span<const String> names, StringView name, bool isListed,
                            Array<String>& next, StringBuilderBase& text) noexcept {
    for (const String& listed : names) {
        if (listed.View() == name) {
            continue;
        }

        if (auto copied = PushUserName(listed.View(), next); !copied) {
            return copied;
        }
    }

    if (isListed) {
        if (auto added = PushUserName(name, next); !added) {
            return added;
        }
    }

    return JoinUserNames(next.View(), text);
}

} // namespace rocks::editor
