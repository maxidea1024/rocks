#include "PseudoText.h"
#include <Localization/TextContext.h>

namespace rocks::detail {

namespace {

// 바꾸는 ASCII 영문자와 그 Latin-1 악센트 글자(UTF-8 두 byte)다(8.5절 글자 표).
struct PseudoLetter {
    char ascii;
    char lead;
    char trail;
};

constexpr PseudoLetter PseudoLetters[] = {
    {'A', '\xC3', '\x80'}, {'a', '\xC3', '\xA0'}, {'C', '\xC3', '\x87'}, {'c', '\xC3', '\xA7'},
    {'E', '\xC3', '\x89'}, {'e', '\xC3', '\xA9'}, {'I', '\xC3', '\x8F'}, {'i', '\xC3', '\xAF'},
    {'N', '\xC3', '\x91'}, {'n', '\xC3', '\xB1'}, {'O', '\xC3', '\x96'}, {'o', '\xC3', '\xB6'},
    {'U', '\xC3', '\x9C'}, {'u', '\xC3', '\xBC'}, {'Y', '\xC3', '\x9D'}, {'y', '\xC3', '\xBD'},
};

// URL로 보는 머리다(md4c permissive 자동 링크 — 주소는 바꾸지 않는다).
constexpr StringView PseudoUrlPrefixes[] = {"http://", "https://", "www.", "mailto:"};

// 줄 머리 블록 표지 뒤의 공백 하나다.
constexpr char PseudoMarkerSpace = ' ';

// 번호 목록 숫자의 최대 자리다(CommonMark).
constexpr usize PseudoOrderedDigitsMax = 9;

// 제목 #의 최대 수다(CommonMark).
constexpr usize PseudoHeadingMarksMax = 6;

// 블록 표지 앞 공백(들여쓰기)의 최대 수다(CommonMark — 넷이면 코드 블록).
constexpr usize PseudoBlockIndentMax = 3;

// 코드 펜스를 이루는 ` 또는 ~ 의 최소 수다(CommonMark).
constexpr usize PseudoFenceMarks = 3;

// 작업 목록 표지 "[ ] " 의 byte 수다.
constexpr usize PseudoTaskMarkerBytes = 4;

constexpr bool IsPseudoAlnum(char value) noexcept {
    return (value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z') ||
           (value >= '0' && value <= '9');
}

// 리치 텍스트 태그 이름의 첫 글자이거나 닫는 태그의 / 다(RichTextMarkup 이름 [A-Za-z0-9_.-] 중 —
// "<-"·"<." 같은 화살표·줄임 표기는 태그로 보지 않는다).
constexpr bool IsPseudoTagStart(char value) noexcept {
    return IsPseudoAlnum(value) || value == '_' || value == '/';
}

// 링크 주소·URL을 끝내는 글자다.
constexpr bool IsPseudoAddressEnd(char value) noexcept {
    return value == ' ' || value == '\t' || value == '\n' || value == '\r' || value == '<' ||
           value == '>' || value == ')';
}

constexpr bool IsPseudoLineSpace(char value) noexcept {
    return value == ' ' || value == '\t';
}

constexpr char PseudoLower(char value) noexcept {
    return value >= 'A' && value <= 'Z' ? static_cast<char>(value - 'A' + 'a') : value;
}

bool PseudoStartsWithUrl(const char* data, usize size) noexcept {
    for (const StringView prefix : PseudoUrlPrefixes) {
        if (prefix.ByteCount() > size) {
            continue;
        }

        bool same = true;
        for (usize index = 0; same && index < prefix.ByteCount(); ++index) {
            same = PseudoLower(data[index]) == prefix.Data()[index];
        }

        if (same) {
            return true;
        }
    }

    return false;
}

// data[index]부터 엔티티(&name; · &#123; · &#x41;)면 그 byte 수, 아니면 0이다(같은 조각 안만).
usize PseudoEntityLength(const char* data, usize size, usize index) noexcept {
    usize end = index + 1;
    while (end < size && (IsPseudoAlnum(data[end]) || data[end] == '#')) {
        ++end;
    }

    if (end == index + 1 || end >= size || data[end] != ';') {
        return 0;
    }

    return end + 1 - index;
}

// text[at]부터 줄 머리 블록 표지 하나면 그 byte 수(뒤 공백 포함), 아니면 0이다.
usize PseudoMarkerLength(StringView text, usize at) noexcept {
    const char* data = text.Data();
    const usize size = text.ByteCount();
    if (at >= size) {
        return 0;
    }

    const char head = data[at];
    if (head == '#') {
        usize end = at;
        while (end < size && data[end] == '#' && end - at < PseudoHeadingMarksMax) {
            ++end;
        }

        return end < size && data[end] == PseudoMarkerSpace ? end + 1 - at : 0;
    }

    if (head == '>') {
        return at + 1 < size && data[at + 1] == PseudoMarkerSpace ? 2 : 1;
    }

    if ((head == '-' || head == '*' || head == '+') && at + 1 < size &&
        data[at + 1] == PseudoMarkerSpace) {
        return 2;
    }

    if (head == '[' && at + PseudoTaskMarkerBytes <= size && data[at + 2] == ']' &&
        data[at + 3] == PseudoMarkerSpace &&
        (data[at + 1] == ' ' || data[at + 1] == 'x' || data[at + 1] == 'X')) {
        return PseudoTaskMarkerBytes;
    }

    usize digits = at;
    while (digits < size && data[digits] >= '0' && data[digits] <= '9' &&
           digits - at < PseudoOrderedDigitsMax) {
        ++digits;
    }

    if (digits > at && digits + 1 < size && (data[digits] == '.' || data[digits] == ')') &&
        data[digits + 1] == PseudoMarkerSpace) {
        return digits + 2 - at;
    }

    return 0;
}

// data가 코드 펜스로 시작하는지다(앞 공백 3칸 이하 뒤 ` 또는 ~ 가 PseudoFenceMarks개 — 같은 조각
// 안만 본다).
bool IsPseudoFenceStart(const char* data, usize size) noexcept {
    usize at = 0;
    while (at < size && data[at] == ' ' && at < PseudoBlockIndentMax) {
        ++at;
    }

    if (at + PseudoFenceMarks > size || (data[at] != '`' && data[at] != '~')) {
        return false;
    }

    for (usize mark = 1; mark < PseudoFenceMarks; ++mark) {
        if (data[at + mark] != data[at]) {
            return false;
        }
    }

    return true;
}

// 줄 끝 \r 을 뗀 줄이다.
StringView PseudoLine(StringView text, usize begin, usize end) noexcept {
    if (end > begin && text.Data()[end - 1] == '\r') {
        --end;
    }

    return text.SliceBytes(begin, end - begin);
}

// 글을 붙이면 블록이 바뀌는 줄이다: 코드 펜스(앞 공백 3칸 이하 뒤 ``` 또는 ~~~), 구분선·setext
// 밑줄(공백 밖이 모두 같은 - * _ = 인 줄).
bool IsPseudoBareLine(StringView line) noexcept {
    const char* data = line.Data();
    const usize size = line.ByteCount();
    if (IsPseudoFenceStart(data, size)) {
        return true;
    }

    char rule = '\0';
    for (usize index = 0; index < size; ++index) {
        const char value = data[index];
        if (IsPseudoLineSpace(value)) {
            continue;
        }

        if (value != '-' && value != '*' && value != '_' && value != '=') {
            return false;
        }

        if (rule != '\0' && value != rule) {
            return false;
        }

        rule = value;
    }

    return rule != '\0';
}

// 표 행이다: 앞뒤 공백을 뗀 줄이 | 로 시작하거나 끝난다(끝에 글을 붙이면 남는 칸이라 버려진다).
bool IsPseudoTableRow(StringView line) noexcept {
    const char* data = line.Data();
    usize begin = 0;
    usize end = line.ByteCount();
    while (begin < end && IsPseudoLineSpace(data[begin])) {
        ++begin;
    }

    while (end > begin && IsPseudoLineSpace(data[end - 1])) {
        --end;
    }

    return end > begin && (data[begin] == '|' || data[end - 1] == '|');
}

// 끝 줄바꿈(\r·\n)을 뗀 글의 끝 위치다.
usize PseudoContentEnd(StringView unit, usize from) noexcept {
    usize end = unit.ByteCount();
    while (end > from && (unit.Data()[end - 1] == '\n' || unit.Data()[end - 1] == '\r')) {
        --end;
    }

    return end;
}

} // namespace

usize PseudoTextWriter::Step(const char* data, usize size, usize index) noexcept {
    const char value = data[index];
    if (verbatim_ != 0) {
        --verbatim_;
        Put(value);
        previous_ = value;
        return 1;
    }

    switch (mode_) {
    case Mode::Tag:
        Put(value);
        if (value == '"') {
            mode_ = Mode::TagQuote;
        } else if (value == '>') {
            mode_ = Mode::Text;
        }

        previous_ = value;
        return 1;
    case Mode::TagQuote:
        Put(value);
        if (value == '"') {
            mode_ = Mode::Tag;
        }

        previous_ = value;
        return 1;
    case Mode::Address:
        if (!IsPseudoAddressEnd(value)) {
            Put(value);
            previous_ = value;
            return 1;
        }

        // 끝 글자는 보통 글자로 다시 읽는다(< 면 태그가 시작될 수 있다).
        mode_ = Mode::Text;
        break;
    case Mode::FenceLine:
        Put(value);
        if (value == '\n') {
            mode_ = Mode::Text;
        }

        previous_ = value;
        return 1;
    case Mode::Text:
        break;
    }

    // 줄 머리의 코드 펜스 줄은 언어 이름까지 그대로다(```cpp 의 cpp는 문법이다).
    if ((previous_ == '\0' || previous_ == '\n') &&
        IsPseudoFenceStart(data + index, size - index)) {
        mode_ = Mode::FenceLine;
        Put(value);
        previous_ = value;
        return 1;
    }

    // 조각 끝의 < 는 다음이 인자 자리(<{Style} ...>)일 수 있어 태그로 본다(보수적 — 아니면 그 뒤
    // 글자가 바뀌지 않을 뿐 대괄호는 붙는다).
    if (value == '<' && (index + 1 == size || IsPseudoTagStart(data[index + 1]))) {
        mode_ = Mode::Tag;
        Put(value);
        previous_ = value;
        return 1;
    }

    if (value == '&') {
        const usize entity = PseudoEntityLength(data, size, index);
        if (entity != 0) {
            verbatim_ = entity - 1;
            Put(value);
            previous_ = value;
            return 1;
        }
    }

    if (value == '(' && previous_ == ']') {
        mode_ = Mode::Address;
        Put(value);
        previous_ = value;
        return 1;
    }

    if (!IsPseudoAlnum(previous_) && PseudoStartsWithUrl(data + index, size - index)) {
        mode_ = Mode::Address;
        Put(value);
        previous_ = value;
        return 1;
    }

    previous_ = value;
    for (const PseudoLetter& letter : PseudoLetters) {
        if (letter.ascii == value) {
            Put(letter.lead);
            Put(letter.trail);
            return 1;
        }
    }

    Put(value);
    return 1;
}

usize PseudoPrefixOffset(StringView unit, bool& separate) noexcept {
    const char* data = unit.Data();
    const usize content = PseudoContentEnd(unit, 0);
    usize firstEnd = 0;
    while (firstEnd < content && data[firstEnd] != '\n') {
        ++firstEnd;
    }

    separate = firstEnd < content && IsPseudoBareLine(PseudoLine(unit, 0, firstEnd));
    if (separate) {
        return 0;
    }

    usize at = 0;
    while (at < content && IsPseudoLineSpace(data[at])) {
        ++at;
    }

    // 표 머리의 첫 | 는 그 뒤에 넣는다(앞에 넣으면 칸이 하나 늘어 표가 아니게 된다).
    if (at < content && data[at] == '|') {
        return at + 1;
    }

    for (usize marker = PseudoMarkerLength(unit, at); marker != 0;
         marker = PseudoMarkerLength(unit, at)) {
        at += marker;
    }

    return at;
}

usize PseudoSuffixOffset(StringView unit, usize prefix, bool& separate) noexcept {
    const char* data = unit.Data();
    const usize end = PseudoContentEnd(unit, prefix);
    usize line = end;
    while (line > 0 && data[line - 1] != '\n') {
        --line;
    }

    // 한 줄 문구는 Markdown 블록이 될 수 없으므로(표·setext 제목은 두 줄 이상) 줄을 나누지 않는다.
    const StringView last = PseudoLine(unit, line, end);
    separate = line > 0 && (IsPseudoBareLine(last) || IsPseudoTableRow(last));
    return end;
}

usize PseudoPaddingCount(StringView source) noexcept {
    usize characters = 0;
    for (usize index = 0; index < source.ByteCount(); ++index) {
        if ((static_cast<uint8>(source.Data()[index]) & 0xC0u) != 0x80u) {
            ++characters;
        }
    }

    constexpr usize Whole = 100;
    return (characters * PseudoExpansionPercent + Whole - 1) / Whole;
}

} // namespace rocks::detail
