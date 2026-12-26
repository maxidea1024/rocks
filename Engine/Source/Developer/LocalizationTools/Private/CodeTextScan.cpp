#include <LocalizationTools/CodeTextScan.h>

#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <Localization/TextKey.h>
#include <Localization/TextMemory.h>
#include "CodeTextRules.h"

namespace rocks {

namespace {

// raw 문자열 구분자의 최대 글자 수다(C++ [lex.string]).
constexpr usize ScanRawDelimiterMax = 16;

// 이 값 이상의 byte는 UTF-8 다중 byte 글자의 일부다(식별자 글자로 본다).
constexpr unsigned char ScanAsciiLimit = 0x80;

// UTF-8 BOM이다(파일 맨 앞에 있으면 건너뛴다).
constexpr StringView ScanUtf8Bom = "\xEF\xBB\xBF";

// 출력할 수 있는 ASCII 범위다(알 수 없는 이스케이프 글자를 메시지에 그대로 적을 때).
constexpr char ScanPrintableFirst = 0x20;
constexpr char ScanPrintableLast = 0x7e;

// 이스케이프의 자리 수와 값 한도다.
constexpr usize ScanOctalDigitsMax = 3;
constexpr usize ScanUniversalShortDigits = 4;
constexpr usize ScanUniversalLongDigits = 8;
constexpr uint32 ScanByteMax = 0xff;
constexpr uint32 ScanCodePointMax = 0x10ffff;
constexpr uint32 ScanSurrogateFirst = 0xd800;
constexpr uint32 ScanSurrogateLast = 0xdfff;

// 정수 리터럴의 기수다.
constexpr uint32 ScanRadixBinary = 2;
constexpr uint32 ScanRadixOctal = 8;
constexpr uint32 ScanRadixDecimal = 10;
constexpr uint32 ScanRadixHex = 16;
constexpr uint32 ScanHexLetterBase = 10;

// 오류 메시지 조립 버퍼와 리터럴 값 버퍼의 처음 크기다.
constexpr usize ScanMessageBytes = 192;
constexpr usize ScanCodePointBytes = 8;

// 값 오류 메시지에 쓰는 이름이다(CheckCodeTextValues).
constexpr CodeTextPartNames ScanPartNames{"LocInfo note", "maxChars"};

// 호출로 보는 앞 식별자다(나머지 식별자 뒤의 `Loc(`는 선언이다).
constexpr StringView ScanCallKeywords[] = {"return", "co_return", "co_yield", "throw",
                                           "case",   "else",      "do"};

// 리터럴 열이 채우는 값이다(UTF-8·문법 오류 메시지를 고른다).
enum class ScanValue : uint8 {
    Key,
    Source,
    Note
};

enum class ScanTokenKind : uint8 {
    End,
    Identifier,
    String,
    Char,
    Number,
    Punct,
    // 전처리 줄의 끝(줄바꿈 앞 — 줄바꿈은 소비하지 않는다)
    DirectiveEnd
};

struct ScanToken {
    ScanTokenKind kind = ScanTokenKind::End;
    usize begin = 0;
    usize end = 0;
    uint32 line = 0;
    uint32 column = 0;
    // 줄의 첫 토큰이다(`#` 전처리 줄 판정).
    bool firstOnLine = false;
    // String: 내용 구간과 꼴이다.
    usize contentBegin = 0;
    usize contentEnd = 0;
    bool raw = false;
    bool prefixed = false;
    bool suffixed = false;
    bool terminated = true;
};

bool ScanIsIdentifierStart(char c) noexcept {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' ||
           static_cast<unsigned char>(c) >= ScanAsciiLimit;
}

bool ScanIsIdentifierPart(char c) noexcept {
    return ScanIsIdentifierStart(c) || (c >= '0' && c <= '9');
}

bool ScanIsDigit(char c) noexcept {
    return c >= '0' && c <= '9';
}

// 16진 글자의 값이다(아니면 ScanRadixHex).
uint32 ScanHexValue(char c) noexcept {
    if (c >= '0' && c <= '9') {
        return static_cast<uint32>(c - '0');
    }

    if (c >= 'a' && c <= 'f') {
        return static_cast<uint32>(c - 'a') + ScanHexLetterBase;
    }

    if (c >= 'A' && c <= 'F') {
        return static_cast<uint32>(c - 'A') + ScanHexLetterBase;
    }

    return ScanRadixHex;
}

class CodeTextScanner {
public:
    CodeTextScanner(StringView text, CodeTextScanResult& out) noexcept
        : text_(text), out_(out), allocator_(TextAllocator()) {
    }

    Result<void> Run() noexcept {
        ScanToken previous;
        ScanToken beforePrevious;
        if (text_.StartsWith(ScanUtf8Bom, StringComparison::CaseSensitive)) {
            pos_ = ScanUtf8Bom.ByteCount();
            lineStart_ = pos_;
        }

        if (auto advanced = Advance(); !advanced) {
            return advanced;
        }

        while (current_.kind != ScanTokenKind::End) {
            ScannedCodeTextKind kind = ScannedCodeTextKind::Loc;
            if (current_.kind == ScanTokenKind::Identifier && IsCallName(current_, kind)) {
                const ScanToken name = current_;
                if (auto advanced = Advance(); !advanced) {
                    return advanced;
                }

                if (IsPunct(current_, "(") && IsCallSite(previous, beforePrevious)) {
                    if (auto parsed = ParseCall(name, kind); !parsed) {
                        return parsed;
                    }

                    // 호출 하나가 끝났다. 다음 토큰의 앞은 `)`다.
                    beforePrevious = ScanToken{};
                    previous = ScanToken{};
                    previous.kind = ScanTokenKind::Punct;
                    continue;
                }

                beforePrevious = previous;
                previous = name;
                continue;
            }

            beforePrevious = previous;
            previous = current_;
            if (auto advanced = Advance(); !advanced) {
                return advanced;
            }
        }

        return Result<void>::Success();
    }

private:
    // 실패한 호출 하나의 오류다.
    struct CallFailure {
        bool failed = false;
        uint32 line = 0;
        uint32 column = 0;
    };

    StringView TokenText(const ScanToken& token) const noexcept {
        return text_.SliceBytes(token.begin, token.end - token.begin);
    }

    bool IsPunct(const ScanToken& token, StringView punct) const noexcept {
        return token.kind == ScanTokenKind::Punct && TokenText(token) == punct;
    }

    bool IsIdentifier(const ScanToken& token, StringView name) const noexcept {
        return token.kind == ScanTokenKind::Identifier && TokenText(token) == name;
    }

    bool IsCallName(const ScanToken& token, ScannedCodeTextKind& kind) const noexcept {
        if (IsIdentifier(token, "Loc")) {
            kind = ScannedCodeTextKind::Loc;
            return true;
        }

        if (IsIdentifier(token, "Invariant")) {
            kind = ScannedCodeTextKind::Invariant;
            return true;
        }

        return false;
    }

    // 앞 토큰으로 호출인지 가른다(7.3절 — 멤버·다른 namespace·선언은 아니다).
    bool IsCallSite(const ScanToken& previous, const ScanToken& beforePrevious) const noexcept {
        // 빌드 규칙(C#)은 `using static` 없이 PackageText.Loc로도 부른다(6.6절).
        if (IsPunct(previous, ".")) {
            return IsIdentifier(beforePrevious, "PackageText");
        }

        if (IsPunct(previous, "->") || IsPunct(previous, ">")) {
            return false;
        }

        if (IsPunct(previous, "::")) {
            return IsIdentifier(beforePrevious, "rocks");
        }

        if (previous.kind == ScanTokenKind::Identifier) {
            for (const StringView keyword : ScanCallKeywords) {
                if (TokenText(previous) == keyword) {
                    return true;
                }
            }

            return false;
        }

        return true;
    }

    char At(usize index) const noexcept {
        return index < text_.ByteCount() ? text_.Data()[index] : '\0';
    }

    void NewLine(usize next) noexcept {
        ++line_;
        lineStart_ = next;
    }

    // 공백·주석·줄 이어짐을 건너뛴다. 전처리 줄 안에서는 줄바꿈에서 멈춘다.
    void SkipSpace() noexcept {
        while (pos_ < text_.ByteCount()) {
            const char c = At(pos_);
            if (c == '\n') {
                if (directive_) {
                    return;
                }

                NewLine(pos_ + 1);
                atLineStart_ = true;
                ++pos_;
            } else if (c == '\\' && At(pos_ + 1) == '\n') {
                NewLine(pos_ + 2);
                pos_ += 2;
            } else if (c == '\\' && At(pos_ + 1) == '\r' && At(pos_ + 2) == '\n') {
                NewLine(pos_ + 3);
                pos_ += 3;
            } else if (c == ' ' || c == '\t' || c == '\r' || c == '\v' || c == '\f') {
                ++pos_;
            } else if (c == '/' && At(pos_ + 1) == '/') {
                // `\`로 끝나는 줄 주석은 다음 줄까지 이어진다.
                while (pos_ < text_.ByteCount() && At(pos_) != '\n') {
                    if (At(pos_) == '\\' && At(pos_ + 1) == '\n') {
                        NewLine(pos_ + 2);
                        pos_ += 2;
                    } else if (At(pos_) == '\\' && At(pos_ + 1) == '\r' && At(pos_ + 2) == '\n') {
                        NewLine(pos_ + 3);
                        pos_ += 3;
                    } else {
                        ++pos_;
                    }
                }
            } else if (c == '/' && At(pos_ + 1) == '*') {
                pos_ += 2;
                while (pos_ < text_.ByteCount() && !(At(pos_) == '*' && At(pos_ + 1) == '/')) {
                    if (At(pos_) == '\n') {
                        NewLine(pos_ + 1);
                    }

                    ++pos_;
                }

                pos_ = pos_ < text_.ByteCount() ? pos_ + 2 : pos_;
            } else {
                return;
            }
        }
    }

    // 따옴표 하나로 끝나는 리터럴(문자열·문자)의 끝까지 간다. pos_는 여는 따옴표다.
    void LexQuoted(ScanToken& token, char quote) noexcept {
        ++pos_;
        token.contentBegin = pos_;
        token.terminated = false;
        while (pos_ < text_.ByteCount()) {
            const char c = At(pos_);
            if (c == '\\') {
                if (At(pos_ + 1) == '\n') {
                    NewLine(pos_ + 2);
                } else if (At(pos_ + 1) == '\r' && At(pos_ + 2) == '\n') {
                    NewLine(pos_ + 3);
                    ++pos_;
                }

                pos_ += 2;
            } else if (c == quote) {
                token.contentEnd = pos_;
                token.terminated = true;
                ++pos_;
                return;
            } else if (c == '\n') {
                break;
            } else {
                ++pos_;
            }
        }

        pos_ = pos_ < text_.ByteCount() ? pos_ : text_.ByteCount();
        token.contentEnd = pos_;
    }

    // raw 문자열이다. pos_는 여는 따옴표다.
    void LexRaw(ScanToken& token) noexcept {
        token.raw = true;
        token.terminated = false;
        const usize delimiterBegin = pos_ + 1;
        usize cursor = delimiterBegin;
        while (cursor < text_.ByteCount() && At(cursor) != '(') {
            const char c = At(cursor);
            if (c == ')' || c == '\\' || c == ' ' || c == '\t' || c == '\n' || c == '"' ||
                cursor - delimiterBegin >= ScanRawDelimiterMax) {
                pos_ = cursor;
                token.contentBegin = cursor;
                token.contentEnd = cursor;
                return;
            }

            ++cursor;
        }

        if (cursor >= text_.ByteCount()) {
            pos_ = text_.ByteCount();
            token.contentBegin = pos_;
            token.contentEnd = pos_;
            return;
        }

        const StringView delimiter = text_.SliceBytes(delimiterBegin, cursor - delimiterBegin);
        token.contentBegin = cursor + 1;
        usize scan = token.contentBegin;
        while (scan < text_.ByteCount()) {
            if (At(scan) == ')' && scan + 1 + delimiter.ByteCount() < text_.ByteCount() &&
                text_.SliceBytes(scan + 1, delimiter.ByteCount()) == delimiter &&
                At(scan + 1 + delimiter.ByteCount()) == '"') {
                token.contentEnd = scan;
                token.terminated = true;
                pos_ = scan + delimiter.ByteCount() + 2;
                return;
            }

            if (At(scan) == '\n') {
                NewLine(scan + 1);
            }

            ++scan;
        }

        token.contentEnd = text_.ByteCount();
        pos_ = text_.ByteCount();
    }

    // 문자열 뒤 사용자 정의 접미다.
    void LexSuffix(ScanToken& token) noexcept {
        if (token.terminated && ScanIsIdentifierStart(At(pos_))) {
            token.suffixed = true;
            while (pos_ < text_.ByteCount() && ScanIsIdentifierPart(At(pos_))) {
                ++pos_;
            }
        }
    }

    // 접두가 붙은 리터럴인지 본다(식별자 뒤 바로 따옴표). 리터럴이면 token을 채우고 참이다.
    bool LexPrefixed(ScanToken& token, StringView identifier) noexcept {
        const char next = At(pos_);
        const bool raw = identifier == "R" || identifier == "u8R" || identifier == "uR" ||
                         identifier == "UR" || identifier == "LR";
        const bool encoded =
            identifier == "u8" || identifier == "u" || identifier == "U" || identifier == "L";
        if (next == '"' && raw) {
            token.kind = ScanTokenKind::String;
            token.prefixed = identifier != "R";
            LexRaw(token);
            LexSuffix(token);
            return true;
        }

        if ((next == '"' || next == '\'') && encoded) {
            token.kind = next == '"' ? ScanTokenKind::String : ScanTokenKind::Char;
            token.prefixed = true;
            LexQuoted(token, next);
            LexSuffix(token);
            return true;
        }

        return false;
    }

    void LexNumber() noexcept {
        while (pos_ < text_.ByteCount()) {
            const char c = At(pos_);
            const char previous = At(pos_ - 1);
            if (ScanIsIdentifierPart(c) || c == '.') {
                ++pos_;
            } else if (c == '\'' && ScanIsIdentifierPart(At(pos_ + 1))) {
                ++pos_;
            } else if ((c == '+' || c == '-') &&
                       (previous == 'e' || previous == 'E' || previous == 'p' || previous == 'P')) {
                ++pos_;
            } else {
                return;
            }
        }
    }

    // 토큰 하나를 읽는다(전처리 줄 처리 없음).
    void Lex(ScanToken& token) noexcept {
        token = ScanToken{};
        SkipSpace();
        token.begin = pos_;
        token.line = line_;
        token.column = static_cast<uint32>(pos_ - lineStart_ + 1);
        token.firstOnLine = atLineStart_;
        if (pos_ >= text_.ByteCount()) {
            token.kind = directive_ ? ScanTokenKind::DirectiveEnd : ScanTokenKind::End;
            token.end = pos_;
            return;
        }

        const char c = At(pos_);
        if (directive_ && c == '\n') {
            token.kind = ScanTokenKind::DirectiveEnd;
            token.end = pos_;
            return;
        }

        atLineStart_ = false;
        if (ScanIsIdentifierStart(c)) {
            while (pos_ < text_.ByteCount() && ScanIsIdentifierPart(At(pos_))) {
                ++pos_;
            }

            if (!LexPrefixed(token, text_.SliceBytes(token.begin, pos_ - token.begin))) {
                token.kind = ScanTokenKind::Identifier;
            }
        } else if (ScanIsDigit(c) || (c == '.' && ScanIsDigit(At(pos_ + 1)))) {
            token.kind = ScanTokenKind::Number;
            ++pos_;
            LexNumber();
        } else if (c == '"') {
            token.kind = ScanTokenKind::String;
            LexQuoted(token, '"');
            LexSuffix(token);
        } else if (c == '\'') {
            token.kind = ScanTokenKind::Char;
            LexQuoted(token, '\'');
        } else {
            token.kind = ScanTokenKind::Punct;
            // `=>`는 C#(빌드 규칙)의 식 본문·switch 식·람다다. 템플릿 인자의 `>`와 가른다.
            const bool pair = (c == ':' && At(pos_ + 1) == ':') ||
                              ((c == '-' || c == '=') && At(pos_ + 1) == '>');
            pos_ += pair ? 2 : 1;
        }

        token.end = pos_;
    }

    // 다음 토큰을 current_에 둔다. 줄 첫 `#`는 전처리 줄로 처리하고 건너뛴다. 괄호 깊이를 센다.
    Result<void> Advance() noexcept {
        while (true) {
            Lex(current_);
            if (current_.kind == ScanTokenKind::Punct && current_.firstOnLine &&
                IsPunct(current_, "#")) {
                // 호출 안의 전처리 줄(`#if` 갈래)은 lexer가 두 갈래를 이어붙이게 되므로 오류다.
                if (inCall_ && depth_ >= callDepth_) {
                    (void)Fail(current_,
                               "a preprocessor line inside a {} call cannot be collected; choose "
                               "the text outside the call",
                               TokenText(callName_));
                }

                if (auto handled = SkipDirective(); !handled) {
                    return handled;
                }

                continue;
            }

            if (IsPunct(current_, "(")) {
                ++depth_;
            } else if (IsPunct(current_, ")") && depth_ > 0) {
                --depth_;
            }

            return Result<void>::Success();
        }
    }

    // 전처리 줄 하나를 건너뛴다. `#define` 본문의 `Loc(`·`Invariant(`는 오류다.
    Result<void> SkipDirective() noexcept {
        directive_ = true;
        ScanToken token;
        Lex(token);
        const bool define = IsIdentifier(token, "define");
        if (define) {
            // 매크로 이름(`#define Loc_H`, `#define Loc(k, s)`)은 본문이 아니다.
            Lex(token);
            if (token.kind != ScanTokenKind::DirectiveEnd && token.kind != ScanTokenKind::End) {
                Lex(token);
            }
        }

        while (token.kind != ScanTokenKind::DirectiveEnd && token.kind != ScanTokenKind::End) {
            ScannedCodeTextKind kind = ScannedCodeTextKind::Loc;
            if (define && IsCallName(token, kind)) {
                const ScanToken name = token;
                Lex(token);
                if (IsPunct(token, "(")) {
                    if (auto reported = Report(name.line, name.column,
                                               "{} inside a macro definition: the text collector "
                                               "cannot read it; call {} directly in code",
                                               TokenText(name), TokenText(name));
                        !reported) {
                        directive_ = false;
                        return reported;
                    }
                }

                continue;
            }

            Lex(token);
        }

        directive_ = false;
        return Result<void>::Success();
    }

    template <typename... Args>
    Result<void> Report(uint32 line, uint32 column, StringView format,
                        const Args&... args) noexcept {
        StringBuilder<ScanMessageBytes> message(allocator_);
        if (auto formatted = message.TryAppendFormat(format, args...); !formatted) {
            return formatted;
        }

        CodeTextScanError error;
        error.line = line;
        error.column = column;
        if (auto assigned = error.message.TryAssign(message.View()); !assigned) {
            return assigned;
        }

        return out_.errors.TryPushBack(Move(error));
    }

    // 호출의 첫 오류를 적는다. 거짓을 돌려준다(읽기를 멈춘다).
    template <typename... Args>
    bool Fail(const ScanToken& at, StringView format, const Args&... args) noexcept {
        if (!failure_.failed) {
            failure_.failed = true;
            failure_.line = at.line;
            failure_.column = at.column;
            failureMessage_.Clear();
            failureStatus_ = failureMessage_.TryAppendFormat(format, args...);
        }

        return false;
    }

    // 끝난 곳이면 닫히지 않은 호출로, 아니면 format으로 실패한다.
    template <typename... Args>
    bool FailAt(const ScanToken& at, StringView format, const Args&... args) noexcept {
        if (at.kind == ScanTokenKind::End) {
            return Fail(callName_, "the {} call is not closed", TokenText(callName_));
        }

        return Fail(at, format, args...);
    }

    // 값 byte를 붙인다. 이스케이프가 잘못된 UTF-8을 만들 수 있으므로 StringBuilder(UTF-8 검사)가
    // 아니라 byte 배열이다.
    bool AppendByte(Array<char>& value, uint32 byte) noexcept {
        allocationStatus_ = value.TryPushBack(static_cast<char>(byte));
        return static_cast<bool>(allocationStatus_);
    }

    bool AppendCodePoint(Array<char>& value, uint32 codePoint) noexcept {
        StringBuilder<ScanCodePointBytes> encoded(allocator_);
        allocationStatus_ = encoded.TryAppendCodePoint(codePoint);
        if (!allocationStatus_) {
            return false;
        }

        const StringView bytes = encoded.View();
        allocationStatus_ = value.TryAppend(Span<const char>(bytes.Data(), bytes.ByteCount()));
        return static_cast<bool>(allocationStatus_);
    }

    // 값의 UTF-8·키 문법 오류다.
    bool FailValue(ScanValue value, const ScanToken& at) noexcept {
        switch (value) {
        case ScanValue::Key:
            return Fail(at, CodeTextKeyFormat, MaxTextKeyBytes);
        case ScanValue::Source:
            return Fail(at, "the source text is not valid UTF-8");
        case ScanValue::Note:
            return Fail(at, "the LocInfo note is not valid UTF-8");
        }

        return false;
    }

    // 보통 문자열 리터럴 내용의 이스케이프를 풀어 붙인다.
    bool DecodeEscapes(const ScanToken& token, Array<char>& value) noexcept {
        usize index = token.contentBegin;
        while (index < token.contentEnd) {
            const char c = At(index);
            if (c != '\\') {
                if (!AppendByte(value, static_cast<unsigned char>(c))) {
                    return false;
                }

                ++index;
                continue;
            }

            const char kind = At(index + 1);
            index += 2;
            uint32 simple = 0;
            switch (kind) {
            case '\'':
            case '"':
            case '?':
            case '\\':
                simple = static_cast<unsigned char>(kind);
                break;
            case 'a':
                simple = '\a';
                break;
            case 'b':
                simple = '\b';
                break;
            case 'f':
                simple = '\f';
                break;
            case 'n':
                simple = '\n';
                break;
            case 'r':
                simple = '\r';
                break;
            case 't':
                simple = '\t';
                break;
            case 'v':
                simple = '\v';
                break;
            case '\n':
                continue;
            case '\r':
                index += At(index) == '\n' ? 1 : 0;
                continue;
            case 'x': {
                uint32 parsed = 0;
                usize digits = 0;
                while (index < token.contentEnd && ScanHexValue(At(index)) < ScanRadixHex) {
                    parsed = parsed * ScanRadixHex + ScanHexValue(At(index));
                    ++index;
                    ++digits;
                    if (parsed > ScanByteMax) {
                        return Fail(token, "the \\x escape is larger than 0xff");
                    }
                }

                if (digits == 0) {
                    return Fail(token, "the \\x escape has no hexadecimal digits");
                }

                if (!AppendByte(value, parsed)) {
                    return false;
                }

                continue;
            }
            case 'u':
            case 'U': {
                const usize digits =
                    kind == 'u' ? ScanUniversalShortDigits : ScanUniversalLongDigits;
                uint32 codePoint = 0;
                for (usize digit = 0; digit < digits; ++digit) {
                    const uint32 nibble = ScanHexValue(At(index + digit));
                    if (index + digit >= token.contentEnd || nibble >= ScanRadixHex) {
                        return Fail(token, "the \\{} escape needs {} hexadecimal digits",
                                    StringView(&kind, 1), digits);
                    }

                    codePoint = codePoint * ScanRadixHex + nibble;
                }

                index += digits;
                if (codePoint > ScanCodePointMax ||
                    (codePoint >= ScanSurrogateFirst && codePoint <= ScanSurrogateLast)) {
                    return Fail(token, "the \\{} escape is not a Unicode scalar value",
                                StringView(&kind, 1));
                }

                if (!AppendCodePoint(value, codePoint)) {
                    return false;
                }

                continue;
            }
            default:
                if (kind >= '0' && kind <= '7') {
                    uint32 parsed = static_cast<uint32>(kind - '0');
                    usize digits = 1;
                    while (digits < ScanOctalDigitsMax && index < token.contentEnd &&
                           At(index) >= '0' && At(index) <= '7') {
                        parsed = parsed * ScanRadixOctal + static_cast<uint32>(At(index) - '0');
                        ++index;
                        ++digits;
                    }

                    if (parsed > ScanByteMax) {
                        return Fail(token, "the octal escape is larger than 0377");
                    }

                    if (!AppendByte(value, parsed)) {
                        return false;
                    }

                    continue;
                }

                if (kind >= ScanPrintableFirst && kind <= ScanPrintableLast) {
                    return Fail(token, "unknown escape sequence '\\{}'", StringView(&kind, 1));
                }

                return Fail(token, "unknown escape sequence: '\\' followed by byte {}",
                            static_cast<uint32>(static_cast<unsigned char>(kind)));
            }

            if (!AppendByte(value, simple)) {
                return false;
            }
        }

        return true;
    }

    // 이웃한 문자열 리터럴의 이어붙인 값을 읽는다. what은 메시지의 인자 이름이다. 잘못된
    // UTF-8은 첫 리터럴 자리의 오류다.
    bool ReadLiteral(StringView what, ScanValue kind, String& out, ScanToken& first) noexcept {
        first = current_;
        if (current_.kind != ScanTokenKind::String) {
            return FailAt(current_, "{} of {} is not a string literal", what, TokenText(callName_));
        }

        Array<char> value(allocator_);
        while (current_.kind == ScanTokenKind::String) {
            if (!current_.terminated) {
                return Fail(current_, "{} of {} is not a closed string literal", what,
                            TokenText(callName_));
            }

            if (current_.prefixed || current_.suffixed) {
                return Fail(current_,
                            "{} of {} is not a plain string literal (no prefix or suffix)", what,
                            TokenText(callName_));
            }

            if (current_.raw) {
                for (usize index = current_.contentBegin; index < current_.contentEnd; ++index) {
                    if (At(index) == '\r' && At(index + 1) == '\n') {
                        continue;
                    }

                    if (!AppendByte(value, static_cast<unsigned char>(At(index)))) {
                        return false;
                    }
                }
            } else if (!DecodeEscapes(current_, value)) {
                return false;
            }

            if (!Step()) {
                return false;
            }
        }

        const StringView bytes(value.Data(), value.Size());
        if (!bytes.ValidateUtf8()) {
            return FailValue(kind, first);
        }

        allocationStatus_ = out.TryAssign(bytes);
        return static_cast<bool>(allocationStatus_);
    }

    // 정수 리터럴(10진·16진·8진·2진, `'` 구분자, u·U 접미)을 읽는다.
    bool ReadInteger(uint32& out) noexcept {
        if (current_.kind != ScanTokenKind::Number) {
            return FailAt(current_, "LocInfo maxChars of {} is not an integer literal",
                          TokenText(callName_));
        }

        const StringView number = TokenText(current_);
        usize index = 0;
        uint32 radix = ScanRadixDecimal;
        if (number.ByteCount() > 1 && number.Data()[0] == '0') {
            const char marker = number.Data()[1];
            if (marker == 'x' || marker == 'X') {
                radix = ScanRadixHex;
                index = 2;
            } else if (marker == 'b' || marker == 'B') {
                radix = ScanRadixBinary;
                index = 2;
            } else {
                radix = ScanRadixOctal;
                index = 1;
            }
        }

        uint64 parsed = 0;
        usize digits = radix == ScanRadixOctal ? 1 : 0;
        while (index < number.ByteCount()) {
            const char c = number.Data()[index];
            if (c == '\'') {
                ++index;
                continue;
            }

            const uint32 digit = ScanHexValue(c);
            if (digit >= radix) {
                break;
            }

            parsed = parsed * radix + digit;
            if (parsed > MaxTextMaxChars) {
                return Fail(current_, "LocInfo maxChars of {} is larger than {}",
                            TokenText(callName_), MaxTextMaxChars);
            }

            ++digits;
            ++index;
        }

        while (index < number.ByteCount() &&
               (number.Data()[index] == 'u' || number.Data()[index] == 'U')) {
            ++index;
        }

        if (digits == 0 || index != number.ByteCount()) {
            return Fail(current_, "LocInfo maxChars of {} is not an integer literal",
                        TokenText(callName_));
        }

        out = static_cast<uint32>(parsed);
        return Step();
    }

    // 지금 토큰을 지나간다(할당 실패면 거짓).
    bool Step() noexcept {
        allocationStatus_ = Advance();
        return static_cast<bool>(allocationStatus_);
    }

    bool Expect(StringView punct, StringView what) noexcept {
        if (!IsPunct(current_, punct)) {
            return FailAt(current_, "expected '{}' {}", punct, what);
        }

        return Step();
    }

    // `LocInfo` 초기화(`{...}`·`LocInfo{...}`·`rocks::LocInfo{...}`)를 읽는다.
    bool ReadInfo(ScannedCodeText& text) noexcept {
        if (IsPunct(current_, "::") || IsIdentifier(current_, "rocks")) {
            if (IsPunct(current_, "::") && !Expect("::", "before rocks::LocInfo")) {
                return false;
            }

            if (!IsIdentifier(current_, "rocks")) {
                return FailAt(current_, "argument 3 of Loc is not a LocInfo initializer");
            }

            if (!Step() || !Expect("::", "after rocks")) {
                return false;
            }

            if (!IsIdentifier(current_, "LocInfo")) {
                return FailAt(current_, "argument 3 of Loc is not a LocInfo initializer");
            }
        }

        if (IsIdentifier(current_, "LocInfo") && !Step()) {
            return false;
        }

        if (!IsPunct(current_, "{")) {
            return FailAt(current_, "argument 3 of Loc is not a LocInfo initializer");
        }

        if (!Step()) {
            return false;
        }

        bool sawNote = false;
        bool sawMaxChars = false;
        while (!IsPunct(current_, "}")) {
            if (!IsPunct(current_, ".")) {
                return FailAt(current_,
                              "LocInfo of {} must use designated initializers "
                              "(.note = \"...\", .maxChars = N)",
                              TokenText(callName_));
            }

            if (!Step()) {
                return false;
            }

            if (!ReadInfoField(text, "=", sawNote, sawMaxChars)) {
                return false;
            }

            if (IsPunct(current_, ",")) {
                if (!Step()) {
                    return false;
                }
            } else if (!IsPunct(current_, "}")) {
                return FailAt(current_, "expected ',' or '}}' in LocInfo of {}",
                              TokenText(callName_));
            }
        }

        return Step();
    }

    // 필드 하나(`note = "..."`)를 읽는다. separator는 이름 뒤의 구두점이다.
    bool ReadInfoField(ScannedCodeText& text, StringView separator, bool& sawNote,
                       bool& sawMaxChars) noexcept {
        const ScanToken field = current_;
        const bool note = IsIdentifier(field, "note");
        if (!note && !IsIdentifier(field, "maxChars")) {
            return FailAt(field, "unknown LocInfo field of {} (use note or maxChars)",
                          TokenText(callName_));
        }

        if ((note && sawNote) || (!note && sawMaxChars)) {
            return Fail(field, "LocInfo field {} appears twice", TokenText(field));
        }

        if (!Step() || !Expect(separator, "after the LocInfo field")) {
            return false;
        }

        if (note) {
            sawNote = true;
            return ReadLiteral("LocInfo note", ScanValue::Note, text.note, noteAt_);
        }

        sawMaxChars = true;
        maxCharsAt_ = current_;
        return ReadInteger(text.maxChars);
    }

    // 빌드 규칙(C#)의 이름 붙은 인자 `note: "..."`·`maxChars: N`을 읽는다(6.6절). C++에는 없는
    // 꼴이다.
    bool ReadNamedArguments(ScannedCodeText& text) noexcept {
        bool sawNote = false;
        bool sawMaxChars = false;
        while (ReadInfoField(text, ":", sawNote, sawMaxChars)) {
            if (!IsPunct(current_, ",")) {
                return true;
            }

            if (!Step()) {
                return false;
            }
        }

        return false;
    }

    // 값 검사다(컴파일 때와 같은 규칙 — 4.5절, Sparks 수집과 한 구현). UTF-8은 ReadLiteral이 이미
    // 보았다. 서식 문법은 Loc만 본다.
    bool CheckValues(const ScannedCodeText& text) noexcept {
        StringBuilder<ScanMessageBytes> message(allocator_);
        CodeTextPart part = CodeTextPart::Source;
        auto checked = text.kind == ScannedCodeTextKind::Invariant
                           ? CheckCodeTextSource(text.source.View(), message)
                           : CheckCodeTextValues(CodeTextValues{text.key.View(), text.source.View(),
                                                                text.note.View(), text.maxChars},
                                                 ScanPartNames, part, message);
        if (!checked) {
            allocationStatus_ = Result<void>::Failure(checked.Error());
            return false;
        }

        return checked.Value() || Fail(PartToken(part), "{}", message.View());
    }

    // 값의 자리다(오류 위치).
    const ScanToken& PartToken(CodeTextPart part) const noexcept {
        switch (part) {
        case CodeTextPart::Key:
            return keyAt_;
        case CodeTextPart::Note:
            return noteAt_;
        case CodeTextPart::Source:
            return sourceAt_;
        case CodeTextPart::MaxChars:
            return maxCharsAt_;
        }

        return callName_;
    }

    // 호출 하나를 읽는다. current_는 `(`다. 끝나면 current_는 `)` 다음 토큰이다.
    Result<void> ParseCall(const ScanToken& name, ScannedCodeTextKind kind) noexcept {
        callName_ = name;
        failure_ = CallFailure{};
        allocationStatus_ = Result<void>::Success();
        failureStatus_ = Result<void>::Success();
        const usize callDepth = depth_;
        bool closed = false;
        maxCharsAt_ = ScanToken{};
        inCall_ = true;
        callDepth_ = callDepth;

        ScannedCodeText text;
        text.kind = kind;
        text.line = name.line;
        text.column = name.column;
        bool ok = Step();
        if (ok && kind == ScannedCodeTextKind::Loc) {
            ok = ReadLiteral("argument 1 (key)", ScanValue::Key, text.key, keyAt_) &&
                 Expect(",", "after the key of Loc") &&
                 ReadLiteral("argument 2 (source)", ScanValue::Source, text.source, sourceAt_);
            if (ok && IsPunct(current_, ",")) {
                ok = Step();
                const bool named =
                    IsIdentifier(current_, "note") || IsIdentifier(current_, "maxChars");
                ok = ok && (named ? ReadNamedArguments(text) : ReadInfo(text));
            }
        } else if (ok) {
            ok = ReadLiteral("argument 1 (source)", ScanValue::Source, text.source, sourceAt_);
        }

        if (ok) {
            closed = IsPunct(current_, ")");
            ok = Expect(")", "to close the call");
        }

        if (ok) {
            ok = CheckValues(text);
        }

        inCall_ = false;
        ok = ok && !failure_.failed;
        if (!allocationStatus_) {
            return Move(allocationStatus_);
        }

        if (!failureStatus_) {
            return Move(failureStatus_);
        }

        if (ok) {
            return out_.texts.TryPushBack(Move(text));
        }

        if (auto reported = Report(failure_.line, failure_.column, "{}", failureMessage_.View());
            !reported) {
            return reported;
        }

        // 오류 뒤에는 그 호출을 닫는 `)`까지 건너뛴다.
        while (!closed && current_.kind != ScanTokenKind::End) {
            const bool closing = IsPunct(current_, ")") && depth_ < callDepth;
            if (auto advanced = Advance(); !advanced) {
                return advanced;
            }

            if (closing) {
                break;
            }
        }

        return Result<void>::Success();
    }

    StringView text_;
    CodeTextScanResult& out_;
    Allocator& allocator_;
    usize pos_ = 0;
    uint32 line_ = 1;
    usize lineStart_ = 0;
    bool atLineStart_ = true;
    bool directive_ = false;
    usize depth_ = 0;
    ScanToken current_;

    // 읽는 중인 호출의 상태다.
    ScanToken callName_;
    ScanToken keyAt_;
    ScanToken sourceAt_;
    ScanToken noteAt_;
    ScanToken maxCharsAt_;
    // 호출 안(그 `(`의 괄호 깊이 이상)인지다 — 전처리 줄 오류.
    bool inCall_ = false;
    usize callDepth_ = 0;
    CallFailure failure_;
    StringBuilder<ScanMessageBytes> failureMessage_{TextAllocator()};
    Result<void> failureStatus_ = Result<void>::Success();
    Result<void> allocationStatus_ = Result<void>::Success();
};

} // namespace

ScannedCodeText::ScannedCodeText() noexcept
    : key(TextAllocator()), source(TextAllocator()), note(TextAllocator()) {
}

CodeTextScanError::CodeTextScanError() noexcept : message(TextAllocator()) {
}

CodeTextScanResult::CodeTextScanResult() noexcept
    : texts(TextAllocator()), errors(TextAllocator()) {
}

Result<void> ScanCodeTexts(StringView text, CodeTextScanResult& out) noexcept {
    out.texts.Clear();
    out.errors.Clear();
    CodeTextScanner scanner(text, out);
    return scanner.Run();
}

} // namespace rocks
