#include "CodeText.h"

namespace rocks::ui {

namespace {

// offset 뒤의 첫 \n·\r 자리다. 없으면 글의 끝이다.
usize FindLineEnd(StringView text, usize offset) noexcept {
    const char* data = text.Data();
    while (offset < text.ByteCount() && data[offset] != '\n' && data[offset] != '\r') {
        ++offset;
    }

    return offset;
}

// at의 줄 끝이 차지하는 byte다.
usize LineEndBytes(StringView text, usize at) noexcept {
    const bool pair =
        text.Data()[at] == '\r' && at + 1 < text.ByteCount() && text.Data()[at + 1] == '\n';
    return pair ? 2 : 1;
}

} // namespace

Result<void> AppendWithLf(StringView text, String& out) noexcept {
    usize begin = 0;
    while (begin < text.ByteCount()) {
        const usize end = FindLineEnd(text, begin);
        if (auto done = out.TryAppend(text.SliceBytes(begin, end - begin)); !done) {
            return done;
        }

        if (end == text.ByteCount()) {
            break;
        }

        if (auto done = out.TryAppend("\n"); !done) {
            return done;
        }

        begin = end + LineEndBytes(text, end);
    }

    return Result<void>::Success();
}

Result<void> AppendLines(Allocator& allocator, StringView text, Array<String>& out,
                         LineEnding* ending) noexcept {
    usize begin = 0;
    bool found = false;
    while (true) {
        const usize end = FindLineEnd(text, begin);
        String line(allocator);
        if (auto done = line.TryAssign(text.SliceBytes(begin, end - begin)); !done) {
            return done;
        }

        if (auto done = out.TryPushBack(Move(line)); !done) {
            return done;
        }

        if (end == text.ByteCount()) {
            return Result<void>::Success();
        }

        const usize bytes = LineEndBytes(text, end);
        if (ending != nullptr && !found) {
            found = true;
            *ending = bytes == 2                 ? LineEnding::CrLf
                      : text.Data()[end] == '\r' ? LineEnding::Cr
                                                 : LineEnding::Lf;
        }

        begin = end + bytes;
    }
}

StringView LineEndingText(LineEnding ending) noexcept {
    switch (ending) {
    case LineEnding::CrLf:
        return "\r\n";
    case LineEnding::Cr:
        return "\r";
    case LineEnding::Lf:
        break;
    }

    return "\n";
}

bool IsWordByte(char value) noexcept {
    return (value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z') || value == '_' ||
           (value >= '0' && value <= '9') || (static_cast<uint8>(value) & 0x80u) != 0;
}

} // namespace rocks::ui
