#include "TextPoReader.h"

#include "TextPoFormat.h"
#include "TextWaivers.h"

#include <Core/Containers/Span.h>
#include <Platform/Fatal.h>
#include <TextCatalog/CatalogFiles.h>

namespace rocks {

namespace {

constexpr StringView PoReadBom = "\xEF\xBB\xBF";
constexpr StringView PoReadColon = ":";
constexpr char PoReadNewline = '\n';
constexpr char PoReadCarriageReturn = '\r';
constexpr char PoReadQuote = '"';
constexpr char PoReadBackslash = '\\';
constexpr char PoReadComment = '#';
constexpr char PoReadObsolete = '~';
constexpr char PoReadFlags = ',';
constexpr char PoReadIndexOpen = '[';
constexpr char PoReadIndexClose = ']';
constexpr char PoReadUnderscore = '_';
constexpr char PoReadBaseSeparator = ' ';
constexpr char PoReadHexEscape = 'x';
constexpr char PoReadNul = '\0';

// 수 이스케이프다(8진 1–3자리, 16진 1–2자리 — byte 하나).
constexpr uint32 PoReadOctalMaxDigits = 3;
constexpr uint32 PoReadHexMaxDigits = 2;
constexpr uint32 PoReadOctalBase = 8;
constexpr uint32 PoReadHexBase = 16;
constexpr uint32 PoReadHexLetterBase = 10;
constexpr uint32 PoReadMaxByte = 0xFF;

// 키워드 줄을 기억하는 값의 수다(PoReadParser::Target의 None·Context·Id·Text).
constexpr usize PoReadFieldTargets = 4;

// 주석 표지(`#,`·`#.`·`#~` 등)의 byte 수와 종류 글자의 자리다.
constexpr usize PoReadCommentMarkBytes = 2;
constexpr usize PoReadCommentKindAt = 1;

// 줄 단위 오류의 열이다(줄 첫 글자).
constexpr uint32 PoReadFirstColumn = 1;

// 보조 지문(`<16 hex> <8 hex 또는 ->`)의 번역 해시가 시작하는 자리다(revision 뒤 구분자 하나).
constexpr usize PoReadBaseTranslationAt = TextWaiverRevisionChars + 1;

bool PoReadIsBlank(char c) noexcept {
    return c == ' ' || c == '\t';
}

// 이름 있는 이스케이프(`\n` 등) 글자의 byte다. 아니면 거짓이다.
bool PoReadNamedEscape(char c, char& out) noexcept {
    switch (c) {
    case '\\':
    case '"':
    case '\'':
    case '?':
        out = c;
        return true;
    case 'n':
        out = '\n';
        return true;
    case 't':
        out = '\t';
        return true;
    case 'r':
        out = '\r';
        return true;
    case 'a':
        out = '\a';
        return true;
    case 'b':
        out = '\b';
        return true;
    case 'f':
        out = '\f';
        return true;
    case 'v':
        out = '\v';
        return true;
    default:
        return false;
    }
}

bool PoReadHexDigit(char c, uint32& value) noexcept {
    if (c >= '0' && c <= '9') {
        value = uint32(c - '0');
        return true;
    }

    if (c >= 'a' && c <= 'f') {
        value = uint32(c - 'a') + PoReadHexLetterBase;
        return true;
    }

    if (c >= 'A' && c <= 'F') {
        value = uint32(c - 'A') + PoReadHexLetterBase;
        return true;
    }

    return false;
}

// 파일 한 번의 읽기다.
class PoReadParser {
public:
    PoReadParser(StringView bytes, TextImportFile& out, TextPoSyntaxError& error) noexcept
        : bytes_(bytes), out_(out), error_(error) {
    }

    Result<bool> Run() noexcept {
        usize pos = bytes_.StartsWith(PoReadBom, StringComparison::CaseSensitive)
                        ? PoReadBom.ByteCount()
                        : 0;
        while (pos < bytes_.ByteCount()) {
            usize end = pos;
            while (end < bytes_.ByteCount() && bytes_.Data()[end] != PoReadNewline) {
                ++end;
            }

            usize lineEnd = end;
            if (lineEnd > pos && bytes_.Data()[lineEnd - 1] == PoReadCarriageReturn) {
                --lineEnd;
            }

            ++line_;
            auto read = Line(bytes_.SliceBytes(pos, lineEnd - pos));
            if (!read || !read.Value()) {
                return read;
            }

            pos = end + 1;
        }

        if (state_ == State::String) {
            return FinishEntry();
        }

        if (state_ != State::Idle) {
            return Fail(line_, PoReadFirstColumn, "the file ends inside an entry");
        }

        return Result<bool>::Success(true);
    }

private:
    enum class State : uint8 {
        Idle,
        Context,
        Id,
        Plural,
        String
    };

    // 문자열 줄이 이어붙는 값이다.
    enum class Target : uint8 {
        None,
        Context,
        Id,
        Text,
        Discard
    };

    Result<bool> Fail(uint32 line, uint32 column, StringView message) noexcept {
        error_.line = line;
        error_.column = column;
        error_.message = message;
        return Result<bool>::Success(false);
    }

    Result<bool> Line(StringView line) noexcept {
        usize at = 0;
        while (at < line.ByteCount() && PoReadIsBlank(line.Data()[at])) {
            ++at;
        }

        if (at == line.ByteCount()) {
            return Result<bool>::Success(true);
        }

        const char first = line.Data()[at];
        if (first == PoReadComment) {
            return Comment(line, at);
        }

        if (first == PoReadQuote) {
            if (target_ == Target::None) {
                return Fail(line_, uint32(at + 1), "a string has no keyword before it");
            }

            return ReadString(line, at);
        }

        return Keyword(line, at);
    }

    Result<bool> Comment(StringView line, usize at) noexcept {
        if (state_ == State::String) {
            if (auto finished = FinishEntry(); !finished || !finished.Value()) {
                return finished;
            }
        } else if (state_ != State::Idle) {
            return Fail(line_, uint32(at + 1), "a comment is inside an entry");
        }

        const StringView rest = line.SliceBytes(at, line.ByteCount() - at);
        const char kind =
            rest.ByteCount() >= PoReadCommentMarkBytes ? rest.Data()[PoReadCommentKindAt] : 0;
        if (kind == PoReadObsolete) {
            // 옛 항목 앞에 모인 표지는 옛 항목 몫이다(다음 항목으로 넘기지 않는다).
            pendingFuzzy_ = false;
            hasPendingBase_ = false;
            return Result<bool>::Success(true);
        }

        if (kind == PoReadFlags) {
            usize start = PoReadCommentMarkBytes;
            while (start <= rest.ByteCount()) {
                usize end = start;
                while (end < rest.ByteCount() && rest.Data()[end] != PoReadFlags) {
                    ++end;
                }

                pendingFuzzy_ = pendingFuzzy_ ||
                                rest.SliceBytes(start, end - start).TrimAscii() == TextPoFuzzyFlag;
                start = end + 1;
            }

            return Result<bool>::Success(true);
        }

        const usize labelBytes = TextPoExtracted.ByteCount() + TextPoBaseLabel.ByteCount();
        if (rest.ByteCount() < labelBytes ||
            !rest.StartsWith(TextPoExtracted, StringComparison::CaseSensitive) ||
            rest.SliceBytes(TextPoExtracted.ByteCount(), TextPoBaseLabel.ByteCount()) !=
                TextPoBaseLabel) {
            return Result<bool>::Success(true);
        }

        const StringView value =
            rest.SliceBytes(labelBytes, rest.ByteCount() - labelBytes).TrimAscii();
        uint64 revision = 0;
        TextAcceptance hash;
        bool hasText = false;
        if (!ParseTextPoBase(value, revision, hash, hasText)) {
            return Result<bool>::Success(true);
        }

        pendingBase_.offset = out_.storage.Size();
        pendingBase_.length = value.ByteCount();
        hasPendingBase_ = true;
        if (auto appended =
                out_.storage.TryAppend(Span<const char>(value.Data(), value.ByteCount()));
            !appended) {
            return Result<bool>::Failure(appended.Error());
        }

        return Result<bool>::Success(true);
    }

    Result<bool> Keyword(StringView line, usize at) noexcept {
        usize end = at;
        while (end < line.ByteCount() && ((line.Data()[end] >= 'a' && line.Data()[end] <= 'z') ||
                                          line.Data()[end] == PoReadUnderscore)) {
            ++end;
        }

        const StringView word = line.SliceBytes(at, end - at);
        bool indexed = false;
        if (end < line.ByteCount() && line.Data()[end] == PoReadIndexOpen) {
            usize close = end + 1;
            while (close < line.ByteCount() && line.Data()[close] >= '0' &&
                   line.Data()[close] <= '9') {
                ++close;
            }

            if (close == end + 1 || close >= line.ByteCount() ||
                line.Data()[close] != PoReadIndexClose) {
                return Fail(line_, uint32(end + 1), "a msgstr index is not a number in brackets");
            }

            indexed = true;
            end = close + 1;
        }

        usize after = end;
        while (after < line.ByteCount() && PoReadIsBlank(line.Data()[after])) {
            ++after;
        }

        const uint32 column = uint32(at + 1);
        const bool known = word == TextPoContextKeyword || word == TextPoIdKeyword ||
                           word == TextPoPluralKeyword || word == TextPoStringKeyword;
        if (!known || (indexed && word != TextPoStringKeyword)) {
            return Fail(line_, column, "unknown keyword");
        }

        if (after >= line.ByteCount() || line.Data()[after] != PoReadQuote) {
            return Fail(line_, uint32(after + 1), "a keyword needs a string after it");
        }

        if (auto placed = Place(word, indexed, column); !placed || !placed.Value()) {
            return placed;
        }

        return ReadString(line, after);
    }

    // 키워드가 항목 차례에 맞는지 보고 이어붙일 값을 정한다.
    Result<bool> Place(StringView word, bool indexed, uint32 column) noexcept {
        const usize offset = out_.storage.Size();
        if (word == TextPoContextKeyword) {
            if (auto finished = FinishIfString(); !finished || !finished.Value()) {
                return finished;
            }

            if (state_ != State::Idle) {
                return Fail(line_, column, "msgctxt must start an entry");
            }

            Begin(column);
            entry_.hasKey = true;
            entry_.key.offset = offset;
            Aim(Target::Context, State::Context);
            return Result<bool>::Success(true);
        }

        if (word == TextPoIdKeyword) {
            if (auto finished = FinishIfString(); !finished || !finished.Value()) {
                return finished;
            }

            if (state_ == State::Idle) {
                Begin(column);
            } else if (state_ != State::Context) {
                return Fail(line_, column, "msgid must start an entry or follow msgctxt");
            }

            entry_.source.offset = offset;
            Aim(Target::Id, State::Id);
            return Result<bool>::Success(true);
        }

        if (word == TextPoPluralKeyword) {
            if (state_ != State::Id) {
                return Fail(line_, column, "msgid_plural must follow msgid");
            }

            entry_.plural = true;
            Aim(Target::Discard, State::Plural);
            return Result<bool>::Success(true);
        }

        const bool follows = state_ == State::Id || state_ == State::Plural ||
                             (indexed && state_ == State::String && entry_.plural);
        if (!follows) {
            return Fail(line_, column, "msgstr must follow msgid");
        }

        if (indexed || state_ == State::Plural) {
            entry_.plural = true;
            Aim(Target::Discard, State::String);
            return Result<bool>::Success(true);
        }

        entry_.text.offset = offset;
        Aim(Target::Text, State::String);
        return Result<bool>::Success(true);
    }

    void Aim(Target target, State state) noexcept {
        target_ = target;
        state_ = state;
        if (target != Target::Discard && target != Target::None) {
            fieldLines_[static_cast<usize>(target)] = line_;
        }
    }

    void Begin(uint32 column) noexcept {
        entry_ = TextImportEntry();
        entry_.hasSource = true;
        entry_.line = line_;
        entry_.column = column;
        entry_.fuzzy = pendingFuzzy_;
        entry_.base = pendingBase_;
        entry_.hasBase = hasPendingBase_;
        pendingFuzzy_ = false;
        hasPendingBase_ = false;
        pendingBase_ = TextImportSpan();
        for (uint32& field : fieldLines_) {
            field = line_;
        }
    }

    // 따옴표 문자열 하나(line[at]이 여는 따옴표)를 풀어 지금 값에 이어붙인다.
    Result<bool> ReadString(StringView line, usize at) noexcept {
        const usize before = out_.storage.Size();
        usize pos = at + 1;
        for (;;) {
            if (pos >= line.ByteCount()) {
                return Fail(line_, uint32(at + 1), "the string is not closed");
            }

            const char c = line.Data()[pos];
            if (c == PoReadQuote) {
                ++pos;
                break;
            }

            if (c != PoReadBackslash) {
                usize run = pos;
                while (run < line.ByteCount() && line.Data()[run] != PoReadQuote &&
                       line.Data()[run] != PoReadBackslash) {
                    ++run;
                }

                if (auto appended =
                        out_.storage.TryAppend(Span<const char>(line.Data() + pos, run - pos));
                    !appended) {
                    return Result<bool>::Failure(appended.Error());
                }

                pos = run;
                continue;
            }

            auto escaped = Escape(line, pos);
            if (!escaped || !escaped.Value()) {
                return escaped;
            }
        }

        while (pos < line.ByteCount() && PoReadIsBlank(line.Data()[pos])) {
            ++pos;
        }

        if (pos < line.ByteCount()) {
            return Fail(line_, uint32(pos + 1), "unexpected text after the string");
        }

        const usize added = out_.storage.Size() - before;
        switch (target_) {
        case Target::Context:
            entry_.key.length += added;
            break;
        case Target::Id:
            entry_.source.length += added;
            break;
        case Target::Text:
            entry_.text.length += added;
            break;
        case Target::Discard:
            if (auto resized = out_.storage.TryResize(before); !resized) {
                return Result<bool>::Failure(resized.Error());
            }

            break;
        case Target::None:
            break;
        }

        return Result<bool>::Success(true);
    }

    // line[pos]의 `\` 이스케이프 하나를 풀고 pos를 그 뒤로 옮긴다.
    Result<bool> Escape(StringView line, usize& pos) noexcept {
        const uint32 column = uint32(pos + 1);
        ++pos;
        if (pos >= line.ByteCount()) {
            return Fail(line_, column, "the string is not closed");
        }

        const char e = line.Data()[pos];
        char byte = 0;
        if (PoReadNamedEscape(e, byte)) {
            ++pos;
        } else if (e >= '0' && e < '0' + char(PoReadOctalBase)) {
            uint32 value = 0;
            uint32 digits = 0;
            while (digits < PoReadOctalMaxDigits && pos < line.ByteCount() &&
                   line.Data()[pos] >= '0' && line.Data()[pos] < '0' + char(PoReadOctalBase)) {
                value = value * PoReadOctalBase + uint32(line.Data()[pos] - '0');
                ++digits;
                ++pos;
            }

            if (value > PoReadMaxByte) {
                return Fail(line_, column, "an octal escape is larger than one byte");
            }

            byte = char(value);
        } else if (e == PoReadHexEscape) {
            ++pos;
            uint32 value = 0;
            uint32 digits = 0;
            uint32 digit = 0;
            while (digits < PoReadHexMaxDigits && pos < line.ByteCount() &&
                   PoReadHexDigit(line.Data()[pos], digit)) {
                value = value * PoReadHexBase + digit;
                ++digits;
                ++pos;
            }

            if (digits == 0) {
                return Fail(line_, column, "\\x needs a hexadecimal digit");
            }

            byte = char(value);
        } else {
            return Fail(line_, column, "unknown escape");
        }

        if (auto pushed = out_.storage.TryPushBack(byte); !pushed) {
            return Result<bool>::Failure(pushed.Error());
        }

        return Result<bool>::Success(true);
    }

    Result<bool> FinishIfString() noexcept {
        if (state_ != State::String) {
            return Result<bool>::Success(true);
        }

        return FinishEntry();
    }

    // 지금 항목을 끝낸다(값 검사, 머리 또는 항목 목록).
    Result<bool> FinishEntry() noexcept {
        const TextImportSpan* fields[] = {&entry_.key, &entry_.source, &entry_.text};
        const Target targets[] = {Target::Context, Target::Id, Target::Text};
        for (usize index = 0; index < sizeof(fields) / sizeof(fields[0]); ++index) {
            const StringView value = out_.View(*fields[index]);
            const uint32 line = fieldLines_[static_cast<usize>(targets[index])];
            if (!value.IsValidUtf8()) {
                return Fail(line, PoReadFirstColumn, "the string is not valid UTF-8");
            }

            for (const char c : value) {
                if (c == PoReadNul) {
                    return Fail(line, PoReadFirstColumn, "the string contains NUL");
                }
            }
        }

        state_ = State::Idle;
        target_ = Target::None;
        if (!entry_.hasKey && entry_.source.length == 0) {
            if (out_.hasHeader) {
                return Fail(entry_.line, entry_.column, "the file has two header entries");
            }

            out_.hasHeader = true;
            out_.header = entry_.text;
            return Result<bool>::Success(true);
        }

        if (auto pushed = out_.entries.TryPushBack(entry_); !pushed) {
            return Result<bool>::Failure(pushed.Error());
        }

        return Result<bool>::Success(true);
    }

    StringView bytes_;
    TextImportFile& out_;
    TextPoSyntaxError& error_;
    uint32 line_ = 0;
    State state_ = State::Idle;
    Target target_ = Target::None;
    TextImportEntry entry_;
    // 값마다 키워드 줄이다(Target 값 차례 — UTF-8 오류 자리).
    uint32 fieldLines_[PoReadFieldTargets] = {};
    // 다음 항목 몫의 주석 표지다.
    bool pendingFuzzy_ = false;
    bool hasPendingBase_ = false;
    TextImportSpan pendingBase_;
};

} // namespace

Result<bool> ReadTextPo(StringView bytes, TextImportFile& out, TextPoSyntaxError& error) noexcept {
    if (!out.entries.IsEmpty() || !out.storage.IsEmpty()) {
        platform::Fatal("ReadTextPo needs an empty TextImportFile");
    }

    PoReadParser parser(bytes, out, error);
    return parser.Run();
}

bool FindTextPoHeaderField(StringView header, StringView name, StringView& value) noexcept {
    usize start = 0;
    while (start < header.ByteCount()) {
        usize end = start;
        while (end < header.ByteCount() && header.Data()[end] != PoReadNewline) {
            ++end;
        }

        const StringView line = header.SliceBytes(start, end - start);
        const usize colon = line.Find(PoReadColon, StringComparison::CaseSensitive);
        if (colon != StringView::NotFound) {
            const StringView field = line.SliceBytes(0, colon).TrimAscii();
            const usize valueAt = colon + PoReadColon.ByteCount();
            if (field.ByteCount() == name.ByteCount() &&
                field.StartsWith(name, StringComparison::IgnoreAsciiCase)) {
                value = line.SliceBytes(valueAt, line.ByteCount() - valueAt).TrimAscii();
                return true;
            }
        }

        start = end + 1;
    }

    return false;
}

bool ParseTextPoBase(StringView value, uint64& revision, TextAcceptance& hash,
                     bool& hasText) noexcept {
    if (value.ByteCount() <= PoReadBaseTranslationAt ||
        value.Data()[TextWaiverRevisionChars] != PoReadBaseSeparator) {
        return false;
    }

    uint64 parsedRevision = 0;
    if (!ParseTextWaiverRevision(value.SliceBytes(0, TextWaiverRevisionChars), parsedRevision)) {
        return false;
    }

    const StringView translation =
        value.SliceBytes(PoReadBaseTranslationAt, value.ByteCount() - PoReadBaseTranslationAt);
    TextAcceptance parsedHash;
    const bool parsedText = translation != TextPoNoTranslation;
    if (parsedText && !ParseTextAcceptance(translation, parsedHash)) {
        return false;
    }

    revision = parsedRevision;
    hash = parsedHash;
    hasText = parsedText;
    return true;
}

} // namespace rocks
