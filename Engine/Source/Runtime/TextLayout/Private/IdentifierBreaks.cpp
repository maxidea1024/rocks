#include <TextLayout/IdentifierBreaks.h>

namespace rocks::text {

namespace {

enum class IdentifierLetter : uint8 {
    Space,
    Lowercase,
    Uppercase,
    Digit,
    // 숫자와 글자가 아닌 ASCII 글자다(밑줄, 빼기, 괄호).
    Other
};

IdentifierLetter IdentifierLetterAt(StringView utf8, usize offset) noexcept {
    const auto byte = static_cast<uint8>(utf8.Data()[offset]);
    if (byte >= 0x80 || (byte >= 'a' && byte <= 'z')) {
        return IdentifierLetter::Lowercase;
    }

    if (byte >= 'A' && byte <= 'Z') {
        return IdentifierLetter::Uppercase;
    }

    if (byte >= '0' && byte <= '9') {
        return IdentifierLetter::Digit;
    }

    return byte <= ' ' ? IdentifierLetter::Space : IdentifierLetter::Other;
}

} // namespace

bool IsIdentifierBreak(StringView utf8, usize offset) noexcept {
    if (offset == 0 || offset >= utf8.ByteCount()) {
        return false;
    }

    const IdentifierLetter before = IdentifierLetterAt(utf8, offset - 1);
    const IdentifierLetter after = IdentifierLetterAt(utf8, offset);
    if (before == IdentifierLetter::Space || after == IdentifierLetter::Space) {
        return false;
    }

    if (before == IdentifierLetter::Other || after == IdentifierLetter::Other) {
        return true;
    }

    if (after != IdentifierLetter::Uppercase) {
        return false;
    }

    // 이어진 대문자는 약어다. 뒤에 소문자가 오는 마지막 대문자부터 다음 단어다.
    return before == IdentifierLetter::Lowercase ||
           (offset + 1 < utf8.ByteCount() &&
            IdentifierLetterAt(utf8, offset + 1) == IdentifierLetter::Lowercase);
}

} // namespace rocks::text
