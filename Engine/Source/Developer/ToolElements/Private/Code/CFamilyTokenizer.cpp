#include <ToolElements/Code/CFamilyTokenizer.h>

namespace rocks::ui {

namespace {

enum LineState : uint32 {
    Plain = 0,
    BlockComment = 1
};

bool IsDigit(char value) noexcept {
    return value >= '0' && value <= '9';
}

// ASCII 밖의 byte는 이름 글자로 본다(한글 이름·주석이 연산자로 쪼개지지 않게).
bool IsWordByte(char value) noexcept {
    return (value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z') || value == '_' ||
           IsDigit(value) || (static_cast<uint8>(value) & 0x80u) != 0;
}

bool IsSpace(char value) noexcept {
    return value == ' ' || value == '\t';
}

// text의 at 자리에 pair가 있는지다.
bool IsPair(StringView text, usize at, char first, char second) noexcept {
    return at + 1 < text.ByteCount() && text.Data()[at] == first && text.Data()[at + 1] == second;
}

// 블록 주석이 끝난 다음 자리다. 끝나지 않으면 줄 끝이고 closed가 거짓이다.
usize FindCommentEnd(StringView line, usize at, bool& closed) noexcept {
    for (; at < line.ByteCount(); ++at) {
        if (IsPair(line, at, '*', '/')) {
            closed = true;
            return at + 2;
        }
    }

    closed = false;
    return line.ByteCount();
}

usize FindStringEnd(StringView line, usize at) noexcept {
    const char quote = line.Data()[at];
    for (++at; at < line.ByteCount(); ++at) {
        if (line.Data()[at] == '\\') {
            ++at;
        } else if (line.Data()[at] == quote) {
            return at + 1;
        }
    }

    return line.ByteCount();
}

usize FindNumberEnd(StringView line, usize at) noexcept {
    const char* data = line.Data();
    const bool hex = IsPair(line, at, '0', 'x') || IsPair(line, at, '0', 'X');
    for (++at; at < line.ByteCount(); ++at) {
        // 1e-3처럼 지수의 부호까지 숫자다. 16진수의 e는 자릿수다.
        const bool exponent =
            !hex && (data[at] == '+' || data[at] == '-') && (data[at - 1] | 0x20) == 'e';
        if (!IsWordByte(data[at]) && data[at] != '.' && !exponent) {
            break;
        }
    }

    return at;
}

usize FindWordEnd(StringView line, usize at) noexcept {
    while (at < line.ByteCount() && IsWordByte(line.Data()[at])) {
        ++at;
    }

    return at;
}

bool Less(StringView left, StringView right) noexcept {
    return StringView::CompareBytes(left, right) < 0;
}

bool ContainsSorted(const Array<StringView>& names, StringView name) noexcept {
    usize begin = 0;
    usize end = names.Size();
    while (begin < end) {
        const usize middle = begin + (end - begin) / 2;
        if (Less(names[middle], name)) {
            begin = middle + 1;
        } else {
            end = middle;
        }
    }

    return begin < names.Size() && names[begin] == name;
}

// 같은 종류가 이어지면 앞 조각을 늘린다.
Result<void> Add(Array<CodeToken>& out, usize first, usize end, CodeTokenKind kind) noexcept {
    if (out.Size() > first && out.Last().kind == kind) {
        out.Last().end = end;
        return Result<void>::Success();
    }

    return out.TryPushBack({end, kind});
}

} // namespace

CFamilyTokenizer::CFamilyTokenizer(Allocator& allocator) noexcept
    : keywords_(allocator), types_(allocator) {
}

CFamilyTokenizer::~CFamilyTokenizer() noexcept = default;

Result<void> CFamilyTokenizer::Initialize(const Args& args) noexcept {
    Array<StringView> keywords(keywords_.GetAllocator());
    Array<StringView> types(types_.GetAllocator());
    if (auto added = keywords.TryAppend(args.keywords); !added) {
        return added;
    }

    if (auto added = types.TryAppend(args.types); !added) {
        return added;
    }

    keywords.Sort(Less);
    types.Sort(Less);
    keywords_ = Move(keywords);
    types_ = Move(types);
    preprocessor_ = args.preprocessor;
    return Result<void>::Success();
}

StringView CFamilyTokenizer::LineComment() const noexcept {
    return "//";
}

CodeTokenKind CFamilyTokenizer::WordKind(StringView word) const noexcept {
    if (ContainsSorted(keywords_, word)) {
        return CodeTokenKind::Keyword;
    }

    return ContainsSorted(types_, word) ? CodeTokenKind::Type : CodeTokenKind::Text;
}

Result<uint32> CFamilyTokenizer::TokenizeLine(StringView line, uint32 state,
                                              Array<CodeToken>& out) const noexcept {
    const usize first = out.Size();
    const char* data = line.Data();
    usize at = 0;
    bool lineStart = true;
    while (at < line.ByteCount()) {
        CodeTokenKind kind = CodeTokenKind::Text;
        usize end = at + 1;
        if (state == BlockComment || IsPair(line, at, '/', '*')) {
            bool closed = false;
            end = FindCommentEnd(line, state == BlockComment ? at : at + 2, closed);
            state = closed ? Plain : BlockComment;
            kind = CodeTokenKind::Comment;
        } else if (IsSpace(data[at])) {
            while (end < line.ByteCount() && IsSpace(data[end])) {
                ++end;
            }
        } else if (IsPair(line, at, '/', '/')) {
            end = line.ByteCount();
            kind = CodeTokenKind::Comment;
        } else if (data[at] == '"' || data[at] == '\'') {
            end = FindStringEnd(line, at);
            kind = CodeTokenKind::String;
        } else if (IsDigit(data[at]) ||
                   (data[at] == '.' && at + 1 < line.ByteCount() && IsDigit(data[at + 1]))) {
            end = FindNumberEnd(line, at);
            kind = CodeTokenKind::Number;
        } else if (IsWordByte(data[at])) {
            end = FindWordEnd(line, at);
            kind = WordKind(line.SliceBytes(at, end - at));
        } else if (preprocessor_ && lineStart && data[at] == '#') {
            while (end < line.ByteCount() && IsSpace(data[end])) {
                ++end;
            }

            end = FindWordEnd(line, end);
            kind = CodeTokenKind::Preprocessor;
        } else {
            kind = CodeTokenKind::Operator;
        }

        lineStart = lineStart && kind == CodeTokenKind::Text && IsSpace(data[at]);
        if (auto added = Add(out, first, end, kind); !added) {
            return Result<uint32>::Failure(added.Error());
        }

        at = end;
    }

    return Result<uint32>::Success(state);
}

} // namespace rocks::ui
