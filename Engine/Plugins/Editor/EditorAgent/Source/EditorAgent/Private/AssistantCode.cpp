#include "AssistantCode.h"

#include <Core/Text/StringBuilder.h>
#include <ToolElements/Code/CodeColoring.h>
#include <ToolElements/Code/CodeLanguage.h>
#include <ToolElements/Code/CodeTokenizer.h>
#include <UiCore/Styles/CoreStyles.h>

namespace rocks::editor {

namespace {

constexpr StringView JsonIndent = "  ";
// 이보다 긴 객체와 배열은 줄을 나눈다. 좁은 창의 펼친 줄에 들어가는 길이다.
constexpr usize MaxJsonLine = 48;
constexpr usize MaxJsonDepth = 64;

bool IsJsonSpace(char value) noexcept {
    return value == ' ' || value == '\t' || value == '\n' || value == '\r';
}

usize SkipJsonSpaces(StringView text, usize at) noexcept {
    while (at < text.ByteCount() && IsJsonSpace(text.Data()[at])) {
        ++at;
    }

    return at;
}

// at은 여는 따옴표다. 닫는 따옴표 다음을 돌려준다.
usize FindJsonStringEnd(StringView text, usize at) noexcept {
    for (++at; at < text.ByteCount(); ++at) {
        if (text.Data()[at] == '\\') {
            ++at;
        } else if (text.Data()[at] == '"') {
            return at + 1;
        }
    }

    return text.ByteCount();
}

// 공백이 아닌 조각 하나(글, 문장 부호 하나, 이어진 글자)의 끝이다.
usize FindJsonPieceEnd(StringView text, usize at) noexcept {
    constexpr StringView Marks = "{}[],:";
    if (text.Data()[at] == '"') {
        return FindJsonStringEnd(text, at);
    }

    usize end = at + 1;
    if (Marks.Contains(text.SliceBytes(at, 1))) {
        return end;
    }

    while (end < text.ByteCount() && !IsJsonSpace(text.Data()[end]) && text.Data()[end] != '"' &&
           !Marks.Contains(text.SliceBytes(end, 1))) {
        ++end;
    }

    return end;
}

// at에서 여는 것이 값만 들고 한 줄에 들어가는지다.
bool FitsOnOneJsonLine(StringView text, usize at) noexcept {
    usize length = 1;
    for (at = SkipJsonSpaces(text, at + 1); at < text.ByteCount(); at = SkipJsonSpaces(text, at)) {
        const char value = text.Data()[at];
        if (value == '}' || value == ']') {
            return length + 1 <= MaxJsonLine;
        }

        if (value == '{' || value == '[') {
            return false;
        }

        const usize end = FindJsonPieceEnd(text, at);
        // 쉼표와 콜론 뒤에는 한 칸을 둔다.
        length += end - at + (value == ',' || value == ':' ? 1 : 0);
        if (length >= MaxJsonLine) {
            return false;
        }

        at = end;
    }

    return false;
}

// 끝이 잘린 true, false, null인지다.
bool StartsJsonWord(StringView piece) noexcept {
    return StringView("true").StartsWith(piece) || StringView("false").StartsWith(piece) ||
           StringView("null").StartsWith(piece);
}

void BreakJsonLine(StringBuilder<>& out, usize depth) noexcept {
    out.Append("\n");
    for (usize i = 0; i < depth; ++i) {
        out.Append(JsonIndent);
    }
}

} // namespace

Result<void> AssistantCode::Colorize(StringView language, StringView code,
                                     Array<ui::RichTextColorRange>& colors) noexcept {
    auto made = ui::MakeCodeTokenizer(colors.GetAllocator(), language);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    // 이 창은 어두운 바탕뿐이라 편집기 기본의 색을 쓴다.
    return made.Value()
               ? ui::ColorizeCode(*made.Value(), code, ui::DefaultCodeEditorStyle().syntax, colors)
               : Result<void>::Success();
}

Result<bool> AssistantCode::LooksLikeJson(Allocator& allocator, StringView text) noexcept {
    const StringView body = text.TrimAscii();
    if (!body.StartsWith("{") && !body.StartsWith("[")) {
        return Result<bool>::Success(false);
    }

    auto made = ui::MakeCodeTokenizer(allocator, "json");
    if (!made) {
        return Result<bool>::Failure(made.Error());
    }

    Array<ui::CodeToken> tokens(allocator);
    uint32 state = 0;
    const StringView head = body.LeftBytesAtCodePoint(ui::CodeColoringByteLimit);
    for (usize begin = 0; begin < head.ByteCount();) {
        usize end = begin;
        while (end < head.ByteCount() && head.Data()[end] != '\n') {
            ++end;
        }

        tokens.Clear();
        const StringView line = head.SliceBytes(begin, end - begin).TrimAscii();
        const Result<uint32> left = made.Value()->TokenizeLine(line, state, tokens);
        if (!left) {
            return Result<bool>::Failure(left.Error());
        }

        state = left.Value();
        usize from = 0;
        for (const ui::CodeToken& token : tokens) {
            // 토큰기는 JSON5까지 읽는다. 따옴표 없는 키와 작은따옴표 글은 JSON이 아니다.
            const bool isText = token.kind == ui::CodeTokenKind::String ||
                                token.kind == ui::CodeTokenKind::Property;
            // 뒤가 잘려 낱말이 끊긴 것은 잘못이 아니다.
            const bool isCut = end == head.ByteCount() && token.end == line.ByteCount() &&
                               StartsJsonWord(line.SliceBytes(from, token.end - from));
            if (token.kind == ui::CodeTokenKind::Comment ||
                (token.kind == ui::CodeTokenKind::Error && !isCut) ||
                (isText && line.Data()[from] != '"')) {
                return Result<bool>::Success(false);
            }

            from = token.end;
        }

        begin = end + 1;
    }

    return Result<bool>::Success(true);
}

Result<void> AssistantCode::FormatJson(StringView text, String& out) noexcept {
    StringBuilder<> made(out.GetAllocator());
    // 한 줄로 두는 것 안에서는 줄을 나누지 않는다.
    usize depth = 0;
    bool isInline = false;
    for (usize at = SkipJsonSpaces(text, 0); at < text.ByteCount();) {
        const usize end = FindJsonPieceEnd(text, at);
        const StringView piece = text.SliceBytes(at, end - at);
        const char value = text.Data()[at];
        const usize next = SkipJsonSpaces(text, end);
        if (value == '{' || value == '[') {
            const bool isEmpty =
                next < text.ByteCount() && (text.Data()[next] == '}' || text.Data()[next] == ']');
            made.Append(piece);
            isInline = isEmpty || FitsOnOneJsonLine(text, at);
            if (!isInline) {
                depth = depth < MaxJsonDepth ? depth + 1 : depth;
                BreakJsonLine(made, depth);
            }
        } else if (value == '}' || value == ']') {
            if (!isInline) {
                depth -= depth > 0 ? 1 : 0;
                BreakJsonLine(made, depth);
            }

            isInline = false;
            made.Append(piece);
        } else {
            made.Append(piece);
            if (value == ',' && !isInline) {
                BreakJsonLine(made, depth);
            } else if (value == ',' || value == ':') {
                made.Append(" ");
            }
        }

        // 값마다 한 줄인 글(JSON Lines)은 값마다 줄을 나눈다.
        if (depth == 0 && !isInline && value != ',' && value != ':' && next < text.ByteCount() &&
            text.Data()[next] != ',' && text.Data()[next] != ':') {
            made.Append("\n");
        }

        at = next;
    }

    if (auto done = made.Status(); !done) {
        return done;
    }

    return out.TryAssign(made.View());
}

} // namespace rocks::editor
