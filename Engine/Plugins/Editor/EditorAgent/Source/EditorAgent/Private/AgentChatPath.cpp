#include "AgentChatPath.h"

#include <Platform/Path.h>

namespace rocks::editor {

bool IsAgentPathAbsolute(StringView path) noexcept {
    if (path.IsEmpty()) {
        return false;
    }

    const char first = path.Data()[0];
    if (IsAgentPathSeparator(first)) {
        return path.ByteCount() < 2 || !IsAgentPathSeparator(path.Data()[1]);
    }

    const bool letter = (first >= 'a' && first <= 'z') || (first >= 'A' && first <= 'Z');
    return letter && path.ByteCount() > 2 && path.Data()[1] == ':' &&
           IsAgentPathSeparator(path.Data()[2]);
}

bool IsAgentPathInside(StringView path, StringView folder) noexcept {
    if (path.ByteCount() <= folder.ByteCount() || folder.IsEmpty()) {
        return false;
    }

    for (usize index = 0; index < folder.ByteCount(); ++index) {
        const char left = path.Data()[index];
        const char right = folder.Data()[index];
        const bool same =
            IsAgentPathSeparator(left)
                ? IsAgentPathSeparator(right)
                : EqualsIgnoringAsciiCase(path.SliceBytes(index, 1), folder.SliceBytes(index, 1));
        if (!same) {
            return false;
        }
    }

    return IsAgentPathSeparator(folder.Data()[folder.ByteCount() - 1]) ||
           IsAgentPathSeparator(path.Data()[folder.ByteCount()]);
}

StringView AgentPathName(StringView path) noexcept {
    usize begin = path.ByteCount();
    while (begin > 0 && !IsAgentPathSeparator(path.Data()[begin - 1])) {
        --begin;
    }

    return path.SliceBytes(begin, path.ByteCount() - begin);
}

StringView AgentPathFolder(StringView path) noexcept {
    const usize name = AgentPathName(path).ByteCount();
    return name == path.ByteCount() ? StringView()
                                    : path.SliceBytes(0, path.ByteCount() - name - 1);
}

void AppendAgentNativePath(StringBuilderBase& out, StringView path) noexcept {
    if (platform::NativePathSeparator() == '/') {
        out.Append(path);
        return;
    }

    // 글자가 여러 byte일 수 있어 '/' 사이를 통째로 붙인다.
    usize begin = 0;
    for (usize index = 0; index < path.ByteCount(); ++index) {
        if (path.Data()[index] == '/') {
            out.Append(path.SliceBytes(begin, index - begin)).Append("\\");
            begin = index + 1;
        }
    }

    out.Append(path.SliceBytes(begin, path.ByteCount() - begin));
}

void AppendAgentWrappedPath(StringBuilderBase& out, StringView path) noexcept {
    constexpr StringView BreakHere = "\xE2\x80\x8B";
    usize begin = 0;
    for (usize index = 0; index < path.ByteCount(); ++index) {
        // 맨 앞의 구분자(\\server)에서는 바꾸지 않는다.
        const bool isFolderEnd = index > 0 && IsAgentPathSeparator(path.Data()[index]) &&
                                 !IsAgentPathSeparator(path.Data()[index - 1]);
        if (!isFolderEnd) {
            continue;
        }

        AppendAgentNativePath(out, path.SliceBytes(begin, index + 1 - begin));
        out.Append(BreakHere);
        begin = index + 1;
    }

    AppendAgentNativePath(out, path.SliceBytes(begin, path.ByteCount() - begin));
}

} // namespace rocks::editor
