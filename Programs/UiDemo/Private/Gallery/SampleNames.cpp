#include "SampleNames.h"

namespace rocks::ui::gallery {

namespace {

char LowerAscii(char c) noexcept {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

bool IsTrimmedSpace(char c) noexcept {
    return c == ' ' || c == '\t';
}

} // namespace

int32 CompareNamesNoCase(StringView a, StringView b) noexcept {
    const usize count = a.ByteCount() < b.ByteCount() ? a.ByteCount() : b.ByteCount();
    for (usize i = 0; i < count; ++i) {
        const char x = LowerAscii(a.Data()[i]);
        const char y = LowerAscii(b.Data()[i]);
        if (x != y) {
            return x < y ? -1 : 1;
        }
    }

    if (a.ByteCount() == b.ByteCount()) {
        return 0;
    }

    return a.ByteCount() < b.ByteCount() ? -1 : 1;
}

bool ContainsNameNoCase(StringView text, StringView part) noexcept {
    if (part.ByteCount() > text.ByteCount()) {
        return false;
    }

    for (usize start = 0; start + part.ByteCount() <= text.ByteCount(); ++start) {
        usize i = 0;
        while (i < part.ByteCount() &&
               LowerAscii(text.Data()[start + i]) == LowerAscii(part.Data()[i])) {
            ++i;
        }

        if (i == part.ByteCount()) {
            return true;
        }
    }

    return false;
}

StringView TrimName(StringView text) noexcept {
    usize begin = 0;
    usize end = text.ByteCount();
    while (begin < end && IsTrimmedSpace(text.Data()[begin])) {
        ++begin;
    }

    while (end > begin && IsTrimmedSpace(text.Data()[end - 1])) {
        --end;
    }

    return StringView(text.Data() + begin, end - begin);
}

bool HasPathSeparator(StringView text) noexcept {
    for (usize i = 0; i < text.ByteCount(); ++i) {
        if (text.Data()[i] == '/' || text.Data()[i] == '\\') {
            return true;
        }
    }

    return false;
}

} // namespace rocks::ui::gallery
