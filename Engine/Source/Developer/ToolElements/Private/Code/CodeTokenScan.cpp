#include "CodeTokenScan.h"

#include "CodeText.h"

namespace rocks::ui {

bool IsCodeDigit(char value) noexcept {
    return value >= '0' && value <= '9';
}

bool IsCodeSpace(char value) noexcept {
    return value == ' ' || value == '\t';
}

bool IsCodePair(StringView line, usize at, char first, char second) noexcept {
    return at + 1 < line.ByteCount() && line.Data()[at] == first && line.Data()[at + 1] == second;
}

usize SkipCodeSpaces(StringView line, usize at) noexcept {
    while (at < line.ByteCount() && IsCodeSpace(line.Data()[at])) {
        ++at;
    }

    return at;
}

usize FindBlockCommentEnd(StringView line, usize at, bool& closed) noexcept {
    for (; at < line.ByteCount(); ++at) {
        if (IsCodePair(line, at, '*', '/')) {
            closed = true;
            return at + 2;
        }
    }

    closed = false;
    return line.ByteCount();
}

QuotedEnd FindQuotedEnd(StringView line, usize at) noexcept {
    return FindQuotedEndFrom(line, at + 1, line.Data()[at]);
}

QuotedEnd FindQuotedEndFrom(StringView line, usize at, char quote, bool escapes) noexcept {
    for (; at < line.ByteCount(); ++at) {
        if (escapes && line.Data()[at] == '\\') {
            ++at;
        } else if (line.Data()[at] == quote) {
            return {.end = at + 1, .closed = true};
        }
    }

    return {.end = line.ByteCount(), .continues = at > line.ByteCount()};
}

usize FindNumberEnd(StringView line, usize at, bool separators) noexcept {
    const char* data = line.Data();
    const bool hex = IsCodePair(line, at, '0', 'x') || IsCodePair(line, at, '0', 'X');
    for (++at; at < line.ByteCount(); ++at) {
        // 1e-3처럼 지수의 부호까지 숫자다. 16진수의 e는 자릿수다.
        const bool exponent =
            !hex && (data[at] == '+' || data[at] == '-') && (data[at - 1] | 0x20) == 'e';
        const bool separator = separators && data[at] == '\'' && IsWordByte(data[at - 1]) &&
                               at + 1 < line.ByteCount() && IsWordByte(data[at + 1]);
        if (!IsWordByte(data[at]) && data[at] != '.' && !exponent && !separator) {
            break;
        }
    }

    return at;
}

Result<void> AddCodeToken(Array<CodeToken>& out, usize first, usize end,
                          CodeTokenKind kind) noexcept {
    if (out.Size() > first && out.Last().kind == kind) {
        out.Last().end = end;
        return Result<void>::Success();
    }

    return out.TryPushBack({end, kind});
}

} // namespace rocks::ui
