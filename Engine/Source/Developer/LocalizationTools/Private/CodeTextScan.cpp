#include <LocalizationTools/CodeTextScan.h>

#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <Localization/TextKey.h>
#include <Localization/TextMemory.h>
#include "CodeTextLexer.h"
#include "CodeTextRules.h"

namespace rocks {

namespace {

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
        : lexer_(text), out_(out), allocator_(TextAllocator()) {
    }

    Result<void> Run() noexcept {
        CodeToken previous;
        CodeToken beforePrevious;
        if (auto advanced = Advance(); !advanced) {
            return advanced;
        }

        while (current_.kind != CodeTokenKind::End) {
            ScannedCodeTextKind kind = ScannedCodeTextKind::Loc;
            if (current_.kind == CodeTokenKind::Identifier && IsCallName(current_, kind)) {
                const CodeToken name = current_;
                if (auto advanced = Advance(); !advanced) {
                    return advanced;
                }

                if (IsPunct(current_, "(") && IsCallSite(previous, beforePrevious)) {
                    if (auto parsed = ParseCall(name, kind); !parsed) {
                        return parsed;
                    }

                    // 호출 하나가 끝났다. 다음 토큰의 앞은 `)`다.
                    beforePrevious = CodeToken{};
                    previous = CodeToken{};
                    previous.kind = CodeTokenKind::Punct;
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

    StringView TokenText(const CodeToken& token) const noexcept {
        return lexer_.TextOf(token);
    }

    bool IsPunct(const CodeToken& token, StringView punct) const noexcept {
        return token.kind == CodeTokenKind::Punct && TokenText(token) == punct;
    }

    bool IsIdentifier(const CodeToken& token, StringView name) const noexcept {
        return token.kind == CodeTokenKind::Identifier && TokenText(token) == name;
    }

    bool IsCallName(const CodeToken& token, ScannedCodeTextKind& kind) const noexcept {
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
    bool IsCallSite(const CodeToken& previous, const CodeToken& beforePrevious) const noexcept {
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

        if (previous.kind == CodeTokenKind::Identifier) {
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
        return lexer_.At(index);
    }

    // 다음 토큰을 current_에 둔다. 줄 첫 `#`는 전처리 줄로 처리하고 건너뛴다. 괄호 깊이를 센다.
    Result<void> Advance() noexcept {
        while (true) {
            lexer_.Next(current_);
            if (current_.kind == CodeTokenKind::Punct && current_.firstOnLine &&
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
        lexer_.StopAtLineEnd(true);
        CodeToken token;
        lexer_.Next(token);
        const bool define = IsIdentifier(token, "define");
        if (define) {
            // 매크로 이름(`#define Loc_H`, `#define Loc(k, s)`)은 본문이 아니다.
            lexer_.Next(token);
            if (token.kind != CodeTokenKind::DirectiveEnd && token.kind != CodeTokenKind::End) {
                lexer_.Next(token);
            }
        }

        while (token.kind != CodeTokenKind::DirectiveEnd && token.kind != CodeTokenKind::End) {
            ScannedCodeTextKind kind = ScannedCodeTextKind::Loc;
            if (define && IsCallName(token, kind)) {
                const CodeToken name = token;
                lexer_.Next(token);
                if (IsPunct(token, "(")) {
                    if (auto reported = Report(name.line, name.column,
                                               "{} inside a macro definition: the text collector "
                                               "cannot read it; call {} directly in code",
                                               TokenText(name), TokenText(name));
                        !reported) {
                        lexer_.StopAtLineEnd(false);
                        return reported;
                    }
                }

                continue;
            }

            lexer_.Next(token);
        }

        lexer_.StopAtLineEnd(false);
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
    bool Fail(const CodeToken& at, StringView format, const Args&... args) noexcept {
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
    bool FailAt(const CodeToken& at, StringView format, const Args&... args) noexcept {
        if (at.kind == CodeTokenKind::End) {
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
    bool FailValue(ScanValue value, const CodeToken& at) noexcept {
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
    bool DecodeEscapes(const CodeToken& token, Array<char>& value) noexcept {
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
    bool ReadLiteral(StringView what, ScanValue kind, String& out, CodeToken& first) noexcept {
        first = current_;
        if (current_.kind != CodeTokenKind::String) {
            return FailAt(current_, "{} of {} is not a string literal", what, TokenText(callName_));
        }

        Array<char> value(allocator_);
        while (current_.kind == CodeTokenKind::String) {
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
        if (current_.kind != CodeTokenKind::Number) {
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
        const CodeToken field = current_;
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
    const CodeToken& PartToken(CodeTextPart part) const noexcept {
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
    Result<void> ParseCall(const CodeToken& name, ScannedCodeTextKind kind) noexcept {
        callName_ = name;
        failure_ = CallFailure{};
        allocationStatus_ = Result<void>::Success();
        failureStatus_ = Result<void>::Success();
        const usize callDepth = depth_;
        bool closed = false;
        maxCharsAt_ = CodeToken{};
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
        while (!closed && current_.kind != CodeTokenKind::End) {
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

    CodeTextLexer lexer_;
    CodeTextScanResult& out_;
    Allocator& allocator_;
    usize depth_ = 0;
    CodeToken current_;

    // 읽는 중인 호출의 상태다.
    CodeToken callName_;
    CodeToken keyAt_;
    CodeToken sourceAt_;
    CodeToken noteAt_;
    CodeToken maxCharsAt_;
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
