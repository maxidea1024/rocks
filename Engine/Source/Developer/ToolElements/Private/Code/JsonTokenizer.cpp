#include <ToolElements/Code/JsonTokenizer.h>

#include "CodeText.h"
#include "CodeTokenScan.h"

#include <Core/Move.h>
#include <ToolElements/Code/CodeTokenizer.h>

namespace rocks::ui {

namespace {

// 줄 끝의 state다. 따옴표 글은 JSON5의 \ 줄 이음일 때만 다음 줄로 간다.
enum JsonLineState : uint32 {
    JsonPlain = 0,
    JsonBlockComment = 1,
    JsonDoubleQuoted = 2,
    JsonSingleQuoted = 3
};

bool IsJsonNameByte(char value) noexcept {
    return IsWordByte(value) || value == '$' || static_cast<uint8>(value) >= 0x80;
}

// at 다음에 오는 것이 콜론이면 앞의 이름은 키다.
bool IsJsonKey(StringView line, usize at) noexcept {
    const usize next = SkipCodeSpaces(line, at);
    return next < line.ByteCount() && line.Data()[next] == ':';
}

class JsonTokenizer final : public CodeTokenizer {
public:
    Result<uint32> TokenizeLine(StringView line, uint32 state,
                                Array<CodeToken>& out) const noexcept override;

    StringView LineComment() const noexcept override {
        return "//";
    }

private:
    static usize ReadWord(StringView line, usize at, CodeTokenKind& kind) noexcept;
};

usize JsonTokenizer::ReadWord(StringView line, usize at, CodeTokenKind& kind) noexcept {
    usize end = at;
    while (end < line.ByteCount() && IsJsonNameByte(line.Data()[end])) {
        ++end;
    }

    const StringView word = line.SliceBytes(at, end - at);
    if (IsJsonKey(line, end)) {
        kind = CodeTokenKind::Property;
    } else if (word == "true" || word == "false" || word == "null") {
        kind = CodeTokenKind::Keyword;
    } else if (word == "Infinity" || word == "NaN") {
        kind = CodeTokenKind::Number;
    } else {
        kind = CodeTokenKind::Error;
    }

    return end;
}

Result<uint32> JsonTokenizer::TokenizeLine(StringView line, uint32 state,
                                           Array<CodeToken>& out) const noexcept {
    const usize first = out.Size();
    const char* data = line.Data();
    usize at = 0;
    while (at < line.ByteCount()) {
        CodeTokenKind kind = CodeTokenKind::Error;
        usize end = at + 1;
        const char value = data[at];
        if (state == JsonDoubleQuoted || state == JsonSingleQuoted) {
            const QuotedEnd found =
                FindQuotedEndFrom(line, at, state == JsonDoubleQuoted ? '"' : '\'');
            end = found.end;
            kind = CodeTokenKind::String;
            state = found.continues ? state : static_cast<uint32>(JsonPlain);
        } else if (state == JsonBlockComment || IsCodePair(line, at, '/', '*')) {
            bool closed = false;
            end = FindBlockCommentEnd(line, state == JsonBlockComment ? at : at + 2, closed);
            kind = CodeTokenKind::Comment;
            state = closed ? JsonPlain : JsonBlockComment;
        } else if (IsCodeSpace(value)) {
            end = SkipCodeSpaces(line, at);
            kind = CodeTokenKind::Text;
        } else if (IsCodePair(line, at, '/', '/')) {
            end = line.ByteCount();
            kind = CodeTokenKind::Comment;
        } else if (value == '"' || value == '\'') {
            const QuotedEnd found = FindQuotedEnd(line, at);
            end = found.end;
            kind = found.closed && IsJsonKey(line, end) ? CodeTokenKind::Property
                                                        : CodeTokenKind::String;
            if (found.continues) {
                state = value == '"' ? JsonDoubleQuoted : JsonSingleQuoted;
            }
        } else if (value == '+' || value == '-') {
            const char next = end < line.ByteCount() ? data[end] : '\0';
            if (IsCodeDigit(next) ||
                (next == '.' && end + 1 < line.ByteCount() && IsCodeDigit(data[end + 1]))) {
                end = FindNumberEnd(line, end);
                kind = CodeTokenKind::Number;
            } else if (next == 'I' || next == 'N') {
                end = ReadWord(line, end, kind);
            }
        } else if (IsCodeDigit(value) ||
                   (value == '.' && end < line.ByteCount() && IsCodeDigit(data[end]))) {
            end = FindNumberEnd(line, at);
            kind = CodeTokenKind::Number;
        } else if (IsJsonNameByte(value)) {
            end = ReadWord(line, at, kind);
        } else if (StringView("{}[]:,").Contains(line.SliceBytes(at, 1))) {
            kind = CodeTokenKind::Operator;
        }

        if (auto added = AddCodeToken(out, first, end, kind); !added) {
            return Result<uint32>::Failure(added.Error());
        }

        at = end;
    }

    // 이어진 글 다음의 빈 줄에서 글이 끝난다.
    if (line.IsEmpty() && state != JsonBlockComment) {
        state = JsonPlain;
    }

    return Result<uint32>::Success(state);
}

} // namespace

Result<SharedPtr<const CodeTokenizer>> MakeJsonTokenizer(Allocator& allocator) noexcept {
    using Out = Result<SharedPtr<const CodeTokenizer>>;
    auto made = SharedPtr<JsonTokenizer>::TryMake(allocator);
    return made ? Out::Success(SharedPtr<const CodeTokenizer>(Move(made.Value())))
                : Out::Failure(made.Error());
}

} // namespace rocks::ui
