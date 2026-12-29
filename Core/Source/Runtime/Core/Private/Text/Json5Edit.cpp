#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Text/Json.h>
#include <Core/Text/Json5Edit.h>
#include <Core/Text/StringBuilder.h>

// JSON5 원문 부분 고치기다(Json5Edit.h). 원문은 먼저 JsonDocument(Json5)로 검사하고, 고칠 자리는
// 작은 스캐너가 byte 범위로 찾는다(검사를 통과한 문서만 훑으므로 오류 처리는 범위를 벗어나지 않는
// 정도다). 결과는 다시 읽어 검사한다.
namespace rocks {

namespace {

namespace json5_edit {

// 없는 위치다.
constexpr usize NoOffset = IndexNone;

// 따옴표 키를 풀어 비교할 때 쓰는 고정 칸 크기다(설정 키는 짧다 — 넘으면 맞지 않는 키로 본다).
constexpr usize MaxDecodedKeyBytes = 256;

// 경로 깊이 상한이다(설정 struct 중첩보다 넉넉하다).
constexpr usize MaxEditDepth = 64;

// 객체 멤버 하나의 byte 범위다.
struct Member {
    usize keyStart = 0;
    usize keyEnd = 0;
    usize valueStart = 0;
    usize valueEnd = 0;
    // 멤버 뒤 쉼표 위치(없으면 NoOffset).
    usize comma = NoOffset;
};

// 바꿀 범위 하나다(넣기는 start == end).
struct Replacement {
    usize start = 0;
    usize end = 0;
    StringView text;
};

// 읽기 오류의 엔진 오류 코드다: 할당 실패는 그대로, 나머지는 잘못된 문서다. 오류가 없어도(객체가
// 아닌 문서) InvalidArgument다.
ErrorCode ReadErrorCode(const JsonError& error) noexcept {
    return error.code == JsonErrorCode::OutOfMemory ? ErrorCode::OutOfMemory
                                                    : ErrorCode::InvalidArgument;
}

bool IsLineBreak(char c) noexcept {
    return c == '\n' || c == '\r';
}

bool NamesEqual(StringView left, StringView right, StringComparison comparison) noexcept {
    return comparison == StringComparison::IgnoreAsciiCase ? EqualsIgnoringAsciiCase(left, right)
                                                           : left == right;
}

class Scanner {
public:
    explicit Scanner(StringView text) noexcept : text_(text) {
    }

    char At(usize offset) const noexcept {
        return offset < text_.ByteCount() ? text_.Data()[offset] : '\0';
    }

    usize Size() const noexcept {
        return text_.ByteCount();
    }

    // 공백 문자 하나의 byte 수다(아니면 0). JSON5 공백 중 파일에 나올 만한 것을 본다.
    usize SpaceWidth(usize offset) const noexcept {
        const auto byte = [&](usize at) noexcept { return static_cast<uint8>(At(at)); };
        const char c = At(offset);
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f') {
            return 1;
        }

        if (byte(offset) == 0xC2 && byte(offset + 1) == 0xA0) {
            return 2; // NBSP
        }

        if (byte(offset) == 0xEF && byte(offset + 1) == 0xBB && byte(offset + 2) == 0xBF) {
            return 3; // BOM
        }

        if (byte(offset) == 0xE2 && byte(offset + 1) == 0x80 &&
            (byte(offset + 2) == 0xA8 || byte(offset + 2) == 0xA9)) {
            return 3; // U+2028·U+2029
        }

        return 0;
    }

    // 공백·주석을 건너뛴 위치다.
    usize SkipTrivia(usize offset) const noexcept {
        while (offset < Size()) {
            if (const usize width = SpaceWidth(offset); width != 0) {
                offset += width;
                continue;
            }

            if (At(offset) == '/' && At(offset + 1) == '/') {
                while (offset < Size() && !IsLineBreak(At(offset))) {
                    ++offset;
                }

                continue;
            }

            if (At(offset) == '/' && At(offset + 1) == '*') {
                offset += 2;
                while (offset < Size() && !(At(offset) == '*' && At(offset + 1) == '/')) {
                    ++offset;
                }

                offset = offset < Size() ? offset + 2 : offset;
                continue;
            }

            break;
        }

        return offset;
    }

    // 따옴표 문자열 끝(닫는 따옴표 뒤)이다.
    usize SkipString(usize offset) const noexcept {
        const char quote = At(offset);
        ++offset;
        while (offset < Size() && At(offset) != quote) {
            offset += At(offset) == '\\' ? 2 : 1;
        }

        return offset < Size() ? offset + 1 : Size();
    }

    // 따옴표 없는 토큰(키 이름·수·리터럴)의 끝이다.
    usize SkipBare(usize offset) const noexcept {
        while (offset < Size()) {
            const char c = At(offset);
            if (SpaceWidth(offset) != 0 || c == ',' || c == ':' || c == ']' || c == '}' ||
                c == '/') {
                break;
            }

            ++offset;
        }

        return offset;
    }

    usize SkipKey(usize offset) const noexcept {
        const char c = At(offset);
        return c == '"' || c == '\'' ? SkipString(offset) : SkipBare(offset);
    }

    // 값 하나의 끝이다(실패하면 NoOffset).
    usize SkipValue(usize offset) const noexcept {
        const char c = At(offset);
        if (c == '"' || c == '\'') {
            return SkipString(offset);
        }

        if (c == '{' || c == '[') {
            const char close = c == '{' ? '}' : ']';
            usize at = SkipTrivia(offset + 1);
            while (at < Size() && At(at) != close) {
                if (c == '{') {
                    at = SkipTrivia(SkipKey(at));
                    if (At(at) != ':') {
                        return NoOffset;
                    }

                    at = SkipTrivia(at + 1);
                }

                at = SkipValue(at);
                if (at == NoOffset) {
                    return NoOffset;
                }

                at = SkipTrivia(at);
                if (At(at) == ',') {
                    at = SkipTrivia(at + 1);
                } else if (At(at) != close) {
                    return NoOffset;
                }
            }

            return at < Size() ? at + 1 : NoOffset;
        }

        const usize end = SkipBare(offset);
        return end == offset ? NoOffset : end;
    }

    // open('{' 위치) 객체의 멤버와 닫는 '}' 위치를 읽는다. 오류: 객체가 아니면 InvalidArgument,
    // 할당 실패.
    Result<void> ReadObject(usize open, Array<Member>& members, usize& close) const noexcept {
        const auto invalid = []() noexcept {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        };
        members.Clear();
        if (At(open) != '{') {
            return invalid();
        }

        usize at = SkipTrivia(open + 1);
        while (at < Size()) {
            if (At(at) == '}') {
                close = at;
                return Result<void>::Success();
            }

            Member member;
            member.keyStart = at;
            member.keyEnd = SkipKey(at);
            at = SkipTrivia(member.keyEnd);
            if (At(at) != ':') {
                return invalid();
            }

            member.valueStart = SkipTrivia(at + 1);
            member.valueEnd = SkipValue(member.valueStart);
            if (member.valueEnd == NoOffset) {
                return invalid();
            }

            at = SkipTrivia(member.valueEnd);
            if (At(at) == ',') {
                member.comma = at;
                at = SkipTrivia(at + 1);
            } else if (At(at) != '}') {
                return invalid();
            }

            if (auto pushed = members.TryPushBack(member); !pushed) {
                return pushed;
            }
        }

        return invalid();
    }

    // 키 글자(따옴표면 이스케이프를 푼 내용)가 name과 같은지다.
    bool KeyEquals(const Member& member, StringView name,
                   StringComparison comparison) const noexcept {
        StringView raw = text_.SliceBytes(member.keyStart, member.keyEnd - member.keyStart);
        const char first = At(member.keyStart);
        if (first != '"' && first != '\'') {
            return NamesEqual(raw, name, comparison);
        }

        raw = raw.SliceBytes(1, raw.ByteCount() >= 2 ? raw.ByteCount() - 2 : 0);
        if (!raw.Contains("\\", StringComparison::CaseSensitive)) {
            return NamesEqual(raw, name, comparison);
        }

        char decoded[MaxDecodedKeyBytes];
        usize length = 0;
        for (usize index = 0; index < raw.ByteCount(); ++index) {
            if (length == MaxDecodedKeyBytes) {
                return false;
            }

            char c = raw.Data()[index];
            if (c == '\\' && index + 1 < raw.ByteCount()) {
                const char escaped = raw.Data()[++index];
                switch (escaped) {
                case 'n':
                    c = '\n';
                    break;
                case 't':
                    c = '\t';
                    break;
                case 'r':
                    c = '\r';
                    break;
                case 'b':
                    c = '\b';
                    break;
                case 'f':
                    c = '\f';
                    break;
                default:
                    // \uXXXX·\x 같은 이스케이프 키는 설정 키에 없다 — 맞지 않는 키로 본다.
                    if (escaped == 'u' || escaped == 'x') {
                        return false;
                    }

                    c = escaped;
                    break;
                }
            }

            decoded[length++] = c;
        }

        return NamesEqual(StringView(decoded, length), name, comparison);
    }

    // offset이 든 줄의 시작이다.
    usize LineStart(usize offset) const noexcept {
        while (offset > 0 && !IsLineBreak(At(offset - 1))) {
            --offset;
        }

        return offset;
    }

    // offset이 든 줄의 앞 공백(공백·탭)이다.
    StringView LineIndent(usize offset) const noexcept {
        const usize start = LineStart(offset);
        usize end = start;
        while (At(end) == ' ' || At(end) == '\t') {
            ++end;
        }

        return text_.SliceBytes(start, end - start);
    }

    // [start, end)가 공백뿐인지다(주석이 있으면 거짓). allowColon이면 ':'도 받는다(키와 값 사이).
    bool OnlySpacesBetween(usize start, usize end, bool allowColon) const noexcept {
        usize at = start;
        while (at < end) {
            if (const usize width = SpaceWidth(at); width != 0) {
                at += width;
                continue;
            }

            if (allowColon && At(at) == ':') {
                ++at;
                continue;
            }

            return false;
        }

        return true;
    }

    // 줄 시작부터 offset까지 공백뿐인지다.
    bool OnlySpacesBefore(usize offset) const noexcept {
        for (usize at = LineStart(offset); at < offset; ++at) {
            if (At(at) != ' ' && At(at) != '\t') {
                return false;
            }
        }

        return true;
    }

    // offset부터 줄 끝까지 공백·줄 주석뿐이면 줄바꿈 위치(파일 끝이면 Size)이고, 아니면 NoOffset.
    usize TriviaToLineEnd(usize offset) const noexcept {
        while (At(offset) == ' ' || At(offset) == '\t') {
            ++offset;
        }

        if (At(offset) == '/' && At(offset + 1) == '/') {
            while (offset < Size() && !IsLineBreak(At(offset))) {
                ++offset;
            }
        }

        return offset == Size() || IsLineBreak(At(offset)) ? offset : NoOffset;
    }

    // 줄바꿈 하나(CRLF·LF·CR)를 지난 위치다.
    usize SkipLineBreak(usize offset) const noexcept {
        if (At(offset) == '\r' && At(offset + 1) == '\n') {
            return offset + 2;
        }

        return IsLineBreak(At(offset)) ? offset + 1 : offset;
    }

private:
    StringView text_;
};

// 원문이 공백뿐인지다(없는 파일·빈 파일 — 빈 객체로 본다).
bool IsBlankJson5Text(StringView text) noexcept {
    const Scanner scanner(text);
    return scanner.OnlySpacesBetween(0, text.ByteCount(), false);
}

// 원문이 JSON5 객체 문서인지 검사하고 맨 위 '{' 위치를 준다.
Result<usize> RootObject(Allocator& allocator, StringView text) noexcept {
    JsonDocument document(allocator);
    JsonReadOptions read;
    read.syntax = JsonSyntax::Json5;
    if (const JsonError error = document.Parse(text, read);
        !error.Succeeded() || !document.Root().IsObject()) {
        return Result<usize>::Failure(ReadErrorCode(error));
    }

    const Scanner scanner(text);
    const usize open = scanner.SkipTrivia(0);
    if (scanner.At(open) != '{') {
        return Result<usize>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<usize>::Success(open);
}

// 고친 결과를 다시 읽어 검사한다.
Result<void> CheckEdited(Allocator& allocator, StringView text) noexcept {
    JsonDocument document(allocator);
    JsonReadOptions read;
    read.syntax = JsonSyntax::Json5;
    if (const JsonError error = document.Parse(text, read);
        !error.Succeeded() || !document.Root().IsObject()) {
        return Result<void>::Failure(ReadErrorCode(error));
    }

    return Result<void>::Success();
}

// text에 replacements(시작 위치 순서, 겹치지 않음)를 적용해 out에 쓴다.
Result<void> ApplyReplacements(StringView text, Span<const Replacement> replacements,
                               String& out) noexcept {
    String built(out.GetAllocator());
    usize copied = 0;
    for (const Replacement& replacement : replacements) {
        if (auto appended = built.TryAppend(text.SliceBytes(copied, replacement.start - copied));
            !appended) {
            return appended;
        }

        if (auto appended = built.TryAppend(replacement.text); !appended) {
            return appended;
        }

        copied = replacement.end;
    }

    if (auto appended = built.TryAppend(text.SliceBytes(copied, text.ByteCount() - copied));
        !appended) {
        return appended;
    }

    out = Move(built);
    return Result<void>::Success();
}

// value(엄격한 JSON 값 하나)를 다시 읽어 둔다(여러 줄 값을 새로 쓸 때 쓴다).
Result<void> ParseValue(StringView value, JsonDocument& out) noexcept {
    if (const JsonError error = out.Parse(value); !error.Succeeded()) {
        return Result<void>::Failure(ReadErrorCode(error));
    }

    return Result<void>::Success();
}

// 새 멤버 글자(`"key": 값` — withKey가 거짓이면 값만)를 쓴다. 남은 경로가 있으면 값은 그 경로의
// 중첩 객체다. 여러 줄은 indent로 들여 쓰고 줄바꿈은 newline이다.
Result<void> BuildMember(Span<const StringView> keys, bool withKey, JsonValue value,
                         StringView indent, StringView newline, StringBuilderBase& out) noexcept {
    StringBuilder<256> json(out.GetAllocator());
    JsonWriter writer(json, JsonWriterOptions{});
    for (usize index = 1; index < keys.Size(); ++index) {
        if (auto begun = writer.BeginObject(); !begun) {
            return begun;
        }

        if (auto keyed = writer.Key(keys[index]); !keyed) {
            return keyed;
        }
    }

    Result<void> written = writer.Value(value);
    for (usize index = 1; written && index < keys.Size(); ++index) {
        written = writer.EndObject();
    }

    if (written) {
        written = writer.Finish();
    }

    if (!written) {
        return written;
    }

    StringBuilder<64> key(out.GetAllocator());
    JsonWriter keyWriter(key, JsonWriterOptions{});
    Result<void> keyed = keyWriter.String(keys[0]);
    if (keyed) {
        keyed = keyWriter.Finish();
    }

    if (!keyed) {
        return keyed;
    }

    StringView keyText = key.View();
    while (!keyText.IsEmpty() && IsLineBreak(keyText.Data()[keyText.ByteCount() - 1])) {
        keyText = keyText.SliceBytes(0, keyText.ByteCount() - 1);
    }

    StringView body = json.View();
    while (!body.IsEmpty() && IsLineBreak(body.Data()[body.ByteCount() - 1])) {
        body = body.SliceBytes(0, body.ByteCount() - 1);
    }

    if (withKey) {
        out.AppendFormat("{}: ", keyText);
    }

    // 줄마다 통째로 붙인다(byte 하나씩 붙이면 여러 byte 글자가 잘못된 UTF-8로 거절된다).
    usize start = 0;
    for (usize index = 0; index < body.ByteCount(); ++index) {
        if (body.Data()[index] != '\n') {
            continue;
        }

        out.Append(body.SliceBytes(start, index - start)).Append(newline).Append(indent);
        start = index + 1;
    }

    return out.Append(body.SliceBytes(start, body.ByteCount() - start)).Status();
}

} // namespace json5_edit

} // namespace

Result<bool> Json5SetMember(StringView text, Span<const StringView> path, StringView value,
                            String& out, const Json5EditOptions& options) noexcept {
    using namespace json5_edit;
    Allocator& allocator = out.GetAllocator();
    if (path.IsEmpty() || path.Size() > MaxEditDepth) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    // 공백뿐인 원문은 빈 객체로 본다(새 파일). 주석만 있는 원문은 JSON5 문서가 아니라 오류다.
    const StringView source = IsBlankJson5Text(text) ? StringView("{}\n") : text;
    auto root = RootObject(allocator, source);
    if (!root) {
        return Result<bool>::Failure(root.Error());
    }

    JsonDocument parsed(allocator);
    if (auto valid = ParseValue(value, parsed); !valid) {
        return Result<bool>::Failure(valid.Error());
    }

    const StringView newline =
        source.Contains("\r\n", StringComparison::CaseSensitive) ? StringView("\r\n") : "\n";
    const Scanner scanner(source);
    Array<Member> members(allocator);
    usize open = root.Value();
    for (usize depth = 0; depth < path.Size(); ++depth) {
        usize close = NoOffset;
        if (auto read = scanner.ReadObject(open, members, close); !read) {
            return Result<bool>::Failure(read.Error());
        }

        usize found = NoOffset;
        for (usize index = 0; index < members.Size(); ++index) {
            found =
                found == NoOffset && scanner.KeyEquals(members[index], path[depth], options.keys)
                    ? index
                    : found;
        }

        if (found != NoOffset && depth + 1 < path.Size()) {
            open = members[found].valueStart;
            if (scanner.At(open) != '{') {
                return Result<bool>::Failure(ErrorCode::InvalidArgument);
            }

            continue;
        }

        StringBuilder<256> member(allocator);
        Replacement edits[2];
        usize editCount = 0;
        if (found != NoOffset) {
            // 있는 값의 글자만 바꾼다.
            const Member& target = members[found];
            const StringView indent = scanner.LineIndent(target.keyStart);
            const StringView keys[] = {path[depth]};
            if (auto built = BuildMember(keys, false, parsed.Root(), indent, newline, member);
                !built) {
                return Result<bool>::Failure(built.Error());
            }

            const StringView valueText = member.View();
            if (source.SliceBytes(target.valueStart, target.valueEnd - target.valueStart) ==
                valueText) {
                if (auto assigned = out.TryAssign(text); !assigned) {
                    return Result<bool>::Failure(assigned.Error());
                }

                return Result<bool>::Success(false);
            }

            edits[editCount++] = {target.valueStart, target.valueEnd, valueText};
        } else if (members.IsEmpty()) {
            // 빈 객체: 안쪽이 공백뿐이면 여러 줄 모양으로 채운다.
            const StringView outer = scanner.LineIndent(open);
            StringBuilder<64> indent(allocator);
            indent.Append(outer);
            for (uint32 index = 0; index < options.indentWidth; ++index) {
                indent.Append(" ");
            }

            if (auto status = indent.Status(); !status) {
                return Result<bool>::Failure(status.Error());
            }

            StringBuilder<256> body(allocator);
            if (auto built = BuildMember(path.Slice(depth, path.Size() - depth), true,
                                         parsed.Root(), indent.View(), newline, body);
                !built) {
                return Result<bool>::Failure(built.Error());
            }

            const bool blank = scanner.SkipTrivia(open + 1) == close &&
                               !source.SliceBytes(open + 1, close - open - 1).Contains("/");
            member.AppendFormat("{}{}{}{}{}", newline, indent.View(), body.View(), newline, outer);
            if (auto status = member.Status(); !status) {
                return Result<bool>::Failure(status.Error());
            }

            edits[editCount++] = {blank ? open + 1 : close, close, member.View()};
        } else {
            const Member& last = members[members.Size() - 1];
            const bool multiline = scanner.OnlySpacesBefore(last.keyStart);
            const StringView indent = multiline ? scanner.LineIndent(last.keyStart) : "";
            StringBuilder<256> body(allocator);
            if (auto built = BuildMember(path.Slice(depth, path.Size() - depth), true,
                                         parsed.Root(), indent, newline, body);
                !built) {
                return Result<bool>::Failure(built.Error());
            }

            const bool trailingComma = last.comma != NoOffset;
            if (!multiline) {
                // 한 줄 객체: `{a: 1}` → `{a: 1, "b": 2}`.
                member.AppendFormat(trailingComma ? " {}," : ", {}", body.View());
                const usize at = trailingComma ? last.comma + 1 : last.valueEnd;
                edits[editCount++] = {at, at, member.View()};
            } else {
                const usize anchor = trailingComma ? last.comma + 1 : last.valueEnd;
                const usize lineEnd = scanner.TriviaToLineEnd(anchor);
                const usize at = lineEnd != NoOffset ? lineEnd : anchor;
                if (!trailingComma && at != last.valueEnd) {
                    edits[editCount++] = {last.valueEnd, last.valueEnd, ","};
                }

                member.AppendFormat("{}{}{}{}{}", !trailingComma && at == last.valueEnd ? "," : "",
                                    newline, indent, body.View(), trailingComma ? "," : "");
                edits[editCount++] = {at, at, member.View()};
            }

            if (auto status = member.Status(); !status) {
                return Result<bool>::Failure(status.Error());
            }
        }

        String edited(allocator);
        if (auto applied =
                ApplyReplacements(source, Span<const Replacement>(edits, editCount), edited);
            !applied) {
            return Result<bool>::Failure(applied.Error());
        }

        if (auto checked = CheckEdited(allocator, edited.View()); !checked) {
            return Result<bool>::Failure(checked.Error());
        }

        out = Move(edited);
        return Result<bool>::Success(true);
    }

    return Result<bool>::Failure(ErrorCode::InvalidArgument); // 경로가 비지 않으면 닿지 않는다
}

Result<bool> Json5RemoveMember(StringView text, Span<const StringView> path, String& out,
                               const Json5EditOptions& options) noexcept {
    using namespace json5_edit;
    Allocator& allocator = out.GetAllocator();
    if (path.IsEmpty() || path.Size() > MaxEditDepth) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    // 공백뿐인 원문(없는 파일)에는 뺄 멤버가 없다 — 원문 그대로 거짓.
    if (IsBlankJson5Text(text)) {
        if (auto assigned = out.TryAssign(text); !assigned) {
            return Result<bool>::Failure(assigned.Error());
        }

        return Result<bool>::Success(false);
    }

    auto root = RootObject(allocator, text);
    if (!root) {
        return Result<bool>::Failure(root.Error());
    }

    // 깊이마다 (객체 멤버, 찾은 번호, 객체 '{'·'}' 위치)를 모은다.
    const Scanner scanner(text);
    Array<Array<Member>> chain(allocator);
    usize found[MaxEditDepth];
    usize opens[MaxEditDepth];
    usize closes[MaxEditDepth];
    usize open = root.Value();
    bool present = true;
    for (usize depth = 0; present && depth < path.Size(); ++depth) {
        if (!chain.TryEmplaceBack(allocator)) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }

        Array<Member>& members = chain[depth];
        usize close = NoOffset;
        if (auto read = scanner.ReadObject(open, members, close); !read) {
            return Result<bool>::Failure(read.Error());
        }

        opens[depth] = open;
        closes[depth] = close;
        found[depth] = NoOffset;
        for (usize index = 0; index < members.Size(); ++index) {
            found[depth] = found[depth] == NoOffset &&
                                   scanner.KeyEquals(members[index], path[depth], options.keys)
                               ? index
                               : found[depth];
        }

        present = found[depth] != NoOffset;
        if (present && depth + 1 < path.Size()) {
            open = members[found[depth]].valueStart;
            present = scanner.At(open) == '{';
        }
    }

    if (!present) {
        if (auto assigned = out.TryAssign(text); !assigned) {
            return Result<bool>::Failure(assigned.Error());
        }

        return Result<bool>::Success(false);
    }

    // 하나뿐인 멤버를 빼면 그 객체가 비므로 위로 올라가 객체째 뺀다(맨 위 객체는 남는다). 그 객체
    // 안(그 멤버 밖)이나 부모 멤버의 키와 값 사이에 주석이 있으면 접지 않는다 — 주석을 지키고 빈
    // 객체를 남긴다.
    const auto foldable = [&](usize at) noexcept {
        const Member& only = chain[at][0];
        const usize memberEnd = only.comma != NoOffset ? only.comma + 1 : only.valueEnd;
        const Member& parent = chain[at - 1][found[at - 1]];
        return chain[at].Size() == 1 &&
               scanner.OnlySpacesBetween(opens[at] + 1, only.keyStart, false) &&
               scanner.OnlySpacesBetween(memberEnd, closes[at], false) &&
               scanner.OnlySpacesBetween(parent.keyEnd, parent.valueStart, true);
    };
    usize depth = path.Size() - 1;
    while (depth > 0 && foldable(depth)) {
        --depth;
    }

    const Array<Member>& members = chain[depth];
    const usize index = found[depth];
    const Member& target = members[index];
    usize start = target.keyStart;
    usize end = target.comma != NoOffset ? target.comma + 1 : target.valueEnd;
    Replacement edits[2];
    usize editCount = 0;
    if (target.comma == NoOffset && index > 0 && members[index - 1].comma != NoOffset) {
        const usize comma = members[index - 1].comma;
        edits[editCount++] = {comma, comma + 1, ""};
    }

    if (scanner.OnlySpacesBefore(start)) {
        if (const usize lineEnd = scanner.TriviaToLineEnd(end); lineEnd != NoOffset) {
            start = scanner.LineStart(start);
            end = scanner.SkipLineBreak(lineEnd);
        }
    }

    edits[editCount++] = {start, end, ""};
    String edited(allocator);
    if (auto applied = ApplyReplacements(text, Span<const Replacement>(edits, editCount), edited);
        !applied) {
        return Result<bool>::Failure(applied.Error());
    }

    if (auto checked = CheckEdited(allocator, edited.View()); !checked) {
        return Result<bool>::Failure(checked.Error());
    }

    out = Move(edited);
    return Result<bool>::Success(true);
}

} // namespace rocks
