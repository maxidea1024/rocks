#include "LaunchFile.h"

#include <Core/Move.h>

namespace rocks::launcher {

namespace {

constexpr StringView ByteOrderMark = "\xEF\xBB\xBF";

// 경로가 이 폴더 안에 머무는지다.
bool StaysInside(StringView path) noexcept {
    if (path.Data()[0] == '\\' || path.Data()[0] == '/') {
        return false;
    }

    usize start = 0;
    for (usize i = 0; i <= path.ByteCount(); ++i) {
        const char value = i < path.ByteCount() ? path.Data()[i] : '/';
        if (value == ':') {
            return false;
        }

        if (value == '\\' || value == '/') {
            if (path.SliceBytes(start, i - start) == StringView("..")) {
                return false;
            }

            start = i + 1;
        }
    }

    return true;
}

} // namespace

LaunchFile::LaunchFile(Allocator& allocator) noexcept
    : allocator_(allocator), executable_(allocator), arguments_(allocator) {
}

LaunchFileError LaunchFile::Parse(StringView text) noexcept {
    executable_.Clear();
    arguments_.Clear();

    LaunchFileError error = LaunchFileError::None;
    if (!text.ValidateUtf8()) {
        return LaunchFileError::BadText;
    }

    for (const char value : text) {
        if (value == '\0') {
            return LaunchFileError::BadText;
        }
    }

    if (text.StartsWith(ByteOrderMark, StringComparison::CaseSensitive)) {
        text = text.SliceBytes(ByteOrderMark.ByteCount(),
                               text.ByteCount() - ByteOrderMark.ByteCount());
    }

    usize lines = 0;
    usize start = 0;
    for (usize i = 0; i <= text.ByteCount() && error == LaunchFileError::None; ++i) {
        if (i < text.ByteCount() && text.Data()[i] != '\n') {
            continue;
        }

        // 마지막 줄바꿈 뒤의 빈 조각은 줄이 아니다.
        if (i == text.ByteCount() && i == start) {
            break;
        }

        error = ++lines > MaxLines ? LaunchFileError::TooManyLines
                                   : AddLine(text.SliceBytes(start, i - start).TrimAscii());
        start = i + 1;
    }

    if (error == LaunchFileError::None && executable_.IsEmpty()) {
        error = LaunchFileError::NoExecutable;
    }

    if (error != LaunchFileError::None) {
        executable_.Clear();
        arguments_.Clear();
    }

    return error;
}

LaunchFileError LaunchFile::AddLine(StringView line) noexcept {
    if (line.IsEmpty() || line.Data()[0] == '#') {
        return LaunchFileError::None;
    }

    if (executable_.IsEmpty()) {
        if (!StaysInside(line)) {
            return LaunchFileError::BadExecutable;
        }

        if (!executable_.TryAssign(line) || !executable_.TryReplace("/", "\\")) {
            return LaunchFileError::OutOfMemory;
        }

        return LaunchFileError::None;
    }

    String argument(allocator_);
    if (!argument.TryAssign(line) || !arguments_.TryPushBack(Move(argument))) {
        return LaunchFileError::OutOfMemory;
    }

    return LaunchFileError::None;
}

} // namespace rocks::launcher
