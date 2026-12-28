#include "CustomCodeReader.h"

#include "CustomCodeScan.h"

// Custom HLSL 토큰 읽기다(Docs/Design/MaterialSystem 6.13절 MS2f5).
namespace rocks::material::detail {

namespace {

bool IsDigit(char character) noexcept {
    return character >= '0' && character <= '9';
}

bool IsBlank(char character) noexcept {
    return character == ' ' || character == '\t' || character == '\v' || character == '\f' ||
           IsCustomLineEnd(character);
}

} // namespace

void CustomCodeReader::SkipBlank() noexcept {
    const char* text = code_.Data();
    const usize size = code_.ByteCount();
    while (at_ < size) {
        const char next = at_ + 1 < size ? text[at_ + 1] : '\0';
        if (IsBlank(text[at_])) {
            ++at_;
        } else if (text[at_] == '/' && next == '/') {
            comment_ = true;
            while (at_ < size && !IsCustomLineEnd(text[at_])) {
                ++at_;
            }
        } else if (text[at_] == '/' && next == '*') {
            comment_ = true;
            at_ += 2;
            while (at_ + 1 < size && !(text[at_] == '*' && text[at_ + 1] == '/')) {
                ++at_;
            }

            unterminatedComment_ = unterminatedComment_ || at_ + 1 >= size;
            at_ = at_ + 1 >= size ? size : at_ + 2;
        } else {
            return;
        }
    }
}

CustomCodeToken CustomCodeReader::Next() noexcept {
    SkipBlank();
    const char* text = code_.Data();
    const usize size = code_.ByteCount();
    if (at_ >= size) {
        return CustomCodeToken{};
    }

    const usize start = at_;
    CustomCodeTokenKind kind = CustomCodeTokenKind::Symbol;
    if (IsCustomIdentifierPart(text[at_])) {
        kind = IsDigit(text[at_]) ? CustomCodeTokenKind::Number : CustomCodeTokenKind::Word;
        while (at_ < size && IsCustomIdentifierPart(text[at_])) {
            ++at_;
        }
    } else if (text[at_] == '"' || text[at_] == '\'') {
        const char quote = text[at_];
        kind = CustomCodeTokenKind::String;
        ++at_;
        while (at_ < size && text[at_] != quote && !IsCustomLineEnd(text[at_])) {
            at_ += text[at_] == '\\' && at_ + 1 < size ? 2 : 1;
        }

        const bool closed = at_ < size && text[at_] == quote;
        unterminatedString_ = unterminatedString_ || !closed;
        at_ += closed ? 1 : 0;
    } else {
        ++at_;
    }

    return CustomCodeToken{kind, StringView(text + start, at_ - start)};
}

} // namespace rocks::material::detail
